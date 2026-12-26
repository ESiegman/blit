#include "datafile.hpp"

#include <algorithm>
#include <charconv>
#include <cstdio>
#include <cstring>

#include "archive.hpp"
#include "arrowtable.hpp"
#include "arraystore.hpp"
#include "base64.hpp"
#include "csv.hpp"
#include "engine.hpp"
#include "fsio.hpp"
#include "inflate.hpp"
#include "matfile.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "sql.hpp"
#include "xmltree.hpp"

namespace blit {

namespace {

std::string lower_ext(std::string_view path) {
    while (path.size() > 1 && path.back() == '/') path.remove_suffix(1);  // (a folder's)
    const size_t slash = path.find_last_of('/');
    const std::string_view base = slash == std::string_view::npos ? path : path.substr(slash + 1);
    const size_t dot = base.find_last_of('.');
    if (dot == std::string_view::npos || dot == 0) return {};
    std::string e(base.substr(dot + 1));
    for (char& c : e) c = static_cast<char>(std::tolower(static_cast<unsigned char>(c)));
    return e;
}

std::string sql_text(std::string_view s) {
    std::string q = "'";
    for (const char c : s) q += c == '\'' ? std::string("''") : std::string(1, c);
    return q + "'";
}

}  // namespace

// ---------------------------------------------------------------- .npy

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
        if (!pages) t->rows_ = 0;  // (a leading axis of 0: no slice, so no rows)
        u64 rest = t->page_;
        for (size_t k = nd - 2; pages && k-- > 0;) {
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
    if (!pages()) return "no slice of " + h_.shape_text();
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
    ArrayType t;
    t.kind = h_.kind, t.size = h_.size, t.swap = h_.swap;
    return array_value_text(t, bytes_->data() + h_.data_at + index * h_.size);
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
    if (e == "h5" || e == "hdf5" || e == "he5" || e == "nc" || e == "nc4" || e == "netcdf" || e == "zarr") return DataKind::kArrays;
    if (e == "zip" && lower_ext(path.substr(0, path.size() - 4)) == "zarr") return DataKind::kArrays;
    return DataKind::kNone;
}

bool is_array_folder(const std::string& path) {
    if (is_remote(path) || fs_kind(path) != 2) return false;
    if (data_kind(path) == DataKind::kArrays) return true;
    for (const ArrayFormat& f : array_formats())
        for (const char* name : f.folder)
            if (fs_kind(path + "/" + name) == 1) return true;
    return false;
}

bool array_name_only(const std::string& path) {
    std::string head, why;
    if (is_remote(path) || data_kind(path) != DataKind::kArrays || !fs_read_range(path, 0, kArrayHead, kArrayHead, &head, &why, {})) return false;
    return !head.empty() && !array_format_of(head, false) && head.find('\0') == std::string::npos;
}

bool is_data_table_path(std::string_view path) {
    const DataKind k = data_kind(path);
    return k != DataKind::kNone && k != DataKind::kNpy;
}

// ---------------------------------------------------------------- engines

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
            try: t = pf.read_table(path)
            except pa.ArrowInvalid:  # (not the file format: its stream, which has no index at its end)
                import pyarrow.ipc
                try:
                    with pa.OSFile(path) as f: t = pyarrow.ipc.open_stream(f).read_all()
                except pa.ArrowInvalid: t = None
                if t is None: raise
            total = t.num_rows; t = t.slice(0, most)
        print("blit-total %d" % total)
        w.writerow(t.column_names)
        cols = [c.to_pylist() for c in t.columns]
        for r in range(t.num_rows): w.writerow([text(c[r]) for c in cols])
        sys.exit(0)
    except ImportError: pass
    try:
        import polars as pl
        if path.lower().endswith(".parquet"): df = pl.read_parquet(path)
        else:
            try: df = pl.read_ipc(path)
            except Exception:
                try: df = pl.read_ipc_stream(path)
                except Exception: df = None
                if df is None: raise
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
elif op in ("h5list", "h5read", "h5npy"):  # (a MAT-file of MATLAB 7.3)
    try:
        import h5py, numpy as np
    except ImportError: missing("h5py")
    import base64, io, struct, zlib
    f = h5py.File(path, "r")
    rows_ = io.StringIO(); w = csv.writer(rows_, lineterminator="\n")  # (after the lines that say what they are: done)
    def attrs(o):
        out = []
        for k, v in o.attrs.items():
            if isinstance(v, np.ndarray) and v.size > 8: v = "%s %s" % (v.dtype, v.shape)
            out.append("%s=%s" % (k, text(v.tolist() if hasattr(v, "tolist") else v)))
        return "; ".join(out)
    # A MAT-file of MATLAB 7.3 is HDF5 with MATLAB's ways: its arrays kept
    # column by column (HDF5's shape is MATLAB's size reversed: shown as
    # MATLAB has them), its class in an attribute, a cell's items and a
    # string's text behind references in #refs#. Its newer objects (string,
    # table, datetime, categorical) are references into #subsystem#/MCOS:
    # neither is read here, only handed on (objects, below).
    def mclass(o):
        c = o.attrs.get("MATLAB_class")
        if c is None: return ""
        return c.decode() if isinstance(c, bytes) else str(c)
    def msize(shape): return "x".join(str(s) for s in reversed(shape)) if len(shape) else "1x1"
    def mobject(o): return isinstance(o, h5py.Dataset) and "MATLAB_object_decode" in o.attrs
    def mempty(o): return isinstance(o, h5py.Dataset) and bool(o.attrs.get("MATLAB_empty", 0))
    def mchars(a):
        try: return "".join(chr(int(c)) for c in np.asarray(a).ravel(order="F"))
        except Exception: return text(a)
    # An object is read by blit itself, by the code that reads one in a
    # MAT-file of MATLAB 5 to 7 (matfile.hpp), so what it is made of is
    # written as those files have it: elements of a type, a size and bytes.
    # HDF5's order is MATLAB's already (its last dimension is the rows). The
    # numbers of a large array are left out (its size is not) until blit
    # asks for them, by its place in MCOS: `whole`.
    MI = {"i1": 1, "u1": 2, "i2": 3, "u2": 4, "i4": 5, "u4": 6, "f4": 7, "f8": 9, "i8": 12, "u8": 13}
    MX = {"i1": 8, "u1": 9, "i2": 10, "u2": 11, "i4": 12, "u4": 13, "f4": 7, "f8": 6, "i8": 14, "u8": 15}
    CLASSES = {"double": 6, "single": 7, "int8": 8, "uint8": 9, "int16": 10, "uint16": 11, "int32": 12, "uint32": 13, "int64": 14, "uint64": 15}
    LARGE = 1 << 20
    def element(t, b):
        if len(b) > 0xFFFFFFF0:
            print("blit-why MATLAB objects of more than 4 GB", file=sys.stderr); sys.exit(4)
        return struct.pack("<II", t, len(b)) + b + bytes(-len(b) % 8)
    def head(cls, dims, flags=0):
        dims = list(dims) + [1] * (2 - len(dims))
        return element(6, struct.pack("<II", cls | flags << 8, 0)) + element(13, struct.pack("<%dQ" % len(dims), *dims)) + element(1, b"")
    def matrix(*parts): return element(14, b"".join(parts))
    def cells(items, dims): return matrix(head(1, dims), *items)
    def struct_of(names, items, dims=(1, 1)):
        names = [n.encode("utf-8") for n in names]; each = max([len(n) for n in names] + [0]) + 1
        return matrix(head(2, dims), element(5, struct.pack("<i", each)), element(1, b"".join(n.ljust(each, b"\0") for n in names)), *items)
    def plain(a):  # (its numbers, of a type MAT-files have)
        a = np.asarray(a)
        if a.dtype == bool: a = a.astype("u1")
        if a.dtype.str[1:] not in MI: a = a.astype("f8")
        return a.astype(a.dtype.newbyteorder("<"))
    def mat(o, leave=False, depth=0):
        if depth > 60: return matrix()
        inside = lambda r: mat(f[r], leave, depth + 1) if r else matrix()
        if isinstance(o, h5py.Group): return struct_of(o.keys(), [mat(o[k], leave, depth + 1) for k in o.keys()])
        c = mclass(o)
        if mobject(o):
            ref = plain(o[()]).ravel()
            return matrix(element(6, struct.pack("<II", 17, 0)), element(1, b""), element(1, b"MCOS"), element(1, c.encode("utf-8")), matrix(head(13, [ref.size, 1]), element(6, ref.astype("<u4").tobytes())))
        if mempty(o):
            dims = [int(x) for x in np.asarray(o[()]).ravel()]
            if c == "cell": return cells([], dims)
            if c == "struct": return struct_of([], [], dims)
            return matrix(head(4 if c == "char" else CLASSES.get(c, 6), dims), element(4 if c == "char" else 9, b""))
        dims = list(reversed(o.shape))
        if h5py.check_ref_dtype(o.dtype) is not None: return cells([inside(r) for r in np.asarray(o[()]).ravel()], dims)
        if c == "char": return matrix(head(4, dims), element(4, np.asarray(o[()]).astype("<u2").tobytes()))
        parts = o.dtype.names or ()
        if not parts and o.dtype.kind not in "biuf": return matrix()
        exact = not parts and o.dtype.str[1:] in ("i8", "u8")  # (a string array's text is in these: a list of variables shows it)
        out = leave and o.size * o.dtype.itemsize > LARGE and not (exact and op == "h5list")
        a = [plain(np.zeros(0, o.dtype[n])) for n in parts] or [plain(np.zeros(0, o.dtype))]
        if not out:
            a = o[()]; a = [plain(a[n]) for n in parts] or [plain(a)]
        k = a[0].dtype.str[1:]
        return matrix(head(CLASSES.get(c, MX[k]), dims, (2 if c == "logical" else 0) | (8 if parts else 0)), *[element(MI[k], x.tobytes()) for x in a[:2]])
    objects = []
    def mobj(o, what):  # (where blit puts what an object says: g a glance at it, s its size, c its class)
        if not objects or objects[-1] != o: objects.append(o)
        return "<blit-object %d%s>" % (len(objects) - 1, what)
    def done(whole=()):
        if objects:
            m = f.get("#subsystem#/MCOS"); items = []
            try: refs = [] if m is None else list(np.asarray(m[()]).ravel())
            except Exception: refs = []
            for i, r in enumerate(refs):
                try: items.append(mat(f[r], 0 < i < len(refs) - 1 and i not in whole) if r else matrix())
                except Exception:
                    if i == 0: items = []; break
                    items.append(matrix())
            z = zlib.compressobj(1); b = z.compress(cells(items, [len(items), 1]))
            for o in objects: b += z.compress(mat(o))
            b = base64.b64encode(b + z.flush()).decode()
            for i in range(0, len(b), 1 << 20): print("blit-objects " + b[i:i + (1 << 20)])  # (a line is only read so far)
        sys.stdout.write(rows_.getvalue()); sys.exit(0)
    def mvalue(v, c):
        # One element as MATLAB would write it: a cell's item from where its reference points.
        if isinstance(v, h5py.Reference):
            if not v: return ""
            o = f[v]
            k = mclass(o)
            if mobject(o): return mobj(o, "g")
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
    if op == "h5list":
        print("blit-listing"); w.writerow(["name", "kind", "shape", "type", "attributes"])
        def each(name, o):
            if name.split("/")[0] in ("#refs#", "#subsystem#"): return
            c = mclass(o)
            if isinstance(o, h5py.Group):
                w.writerow(["/" + name, "group", "", c or "group", attrs(o)]); return
            if mobject(o): w.writerow(["/" + name, "object", mobj(o, "s"), mobj(o, "c"), mobj(o, "g")]); return
            size = msize(o.shape)
            if mempty(o):
                try: size = "x".join(str(int(x)) for x in np.asarray(o[()]).ravel())
                except Exception: size = "0x0"
            w.writerow(["/" + name, "dataset", size, c or str(o.dtype), attrs(o)])
        f.visititems(each)
        done()
    ds = f[sys.argv[3]]
    if not isinstance(ds, h5py.Dataset):
        print("blit-why a group: its datasets are listed under it", file=sys.stderr); sys.exit(4)
    if op == "h5npy":
        if mobject(ds):
            print("blit-why a MATLAB object (%s): its values are in the file's MATLAB-only part, which is not read" % (mclass(ds) or "object"), file=sys.stderr); sys.exit(4)
        if ds.size * ds.dtype.itemsize > (512 << 20):
            print("blit-why larger than 512 MB", file=sys.stderr); sys.exit(4)
        out = sys.argv[4]
        if out.startswith("@tmp/"):  # (a folder of its own, not a name in a /tmp of everyone's)
            import os, tempfile
            out = os.path.join(tempfile.mkdtemp(prefix="blit-"), out[5:])
        np.save(out, np.transpose(ds[()])); print("blit-out " + out); sys.exit(0)
    page, most = int(sys.argv[4]), int(sys.argv[5])
    c = mclass(ds)
    if mobject(ds):
        objects.append(ds); print("blit-object")
        done([int(x) for x in sys.argv[6].split(",") if x])
    if mempty(ds):
        print("blit-pages 1"); print("blit-total 0"); w.writerow(["value"]); done()
    shape = ds.shape; nd = len(shape)
    if nd < 2:
        print("blit-pages 1"); print("blit-total 1"); w.writerow(["value"]); w.writerow([mvalue(np.asarray(ds[()]).ravel()[0], c)]); done()
    # (MATLAB's rows are HDF5's last dimension, its columns the one before; its pages the ones before that.)
    if 0 in shape[:-2]: print("blit-pages 1"); print("blit-total 0"); w.writerow(["value"]); done()  # (no page of it)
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
        done()
    if nd == 2 and rows == 1 and cols > 1:  # (a row vector as a column: one row per element is easier to read)
        print("blit-total %d" % cols); w.writerow(["Value"])
        for v in ds[0:most, 0]: w.writerow([mvalue(v, c)])
        done()
    print("blit-total %d" % rows)
    shown = min(cols, 4096)
    w.writerow([str(k + 1) for k in range(shown)])
    for r in np.transpose(ds[tuple(idx) + (slice(0, shown), slice(0, most))]): w.writerow([mvalue(v, c) for v in r])
    done()
)PY";
}

namespace {

// MATLAB's objects: as many bytes as are taken of them, sent and unpacked.
constexpr size_t kMostSent = size_t{1} << 30;
constexpr u64 kMostObjects = 4ull << 30;

// What the helper said: its leading "blit-" lines taken off.
struct Said {
    u64 total = 0, pages = 1;
    bool listing = false, object = false;  // (object: MATLAB's, to be shown as a table of its own)
    std::string objects;                   // MATLAB's objects as data_helper_py() hands them on, unpacked
    std::string csv;
};

Said said(std::string out) {
    Said s;
    std::string objects;
    size_t at = 0;
    while (out.compare(at, 5, "blit-") == 0) {
        const size_t nl = out.find('\n', at);
        const std::string_view l = std::string_view(out).substr(at, nl == std::string::npos ? std::string::npos : nl - at);
        if (l.starts_with("blit-total ")) s.total = std::strtoull(out.c_str() + at + 11, nullptr, 10);
        else if (l.starts_with("blit-pages ")) s.pages = std::strtoull(out.c_str() + at + 11, nullptr, 10);
        else if (l == "blit-listing") s.listing = true;
        else if (l == "blit-object") s.object = true;
        else if (l.starts_with("blit-objects ")) objects += l.substr(13);
        at = nl == std::string::npos ? out.size() : nl + 1;
    }
    if (!objects.empty()) (void)inflate_to(from_base64(objects), Packed::kZlib, kMostObjects, &s.objects);  // (cut short: read as far as it goes)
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
    auto csv = CsvSource::from_bytes(std::move(s.csv), std::string(name) + ".csv", stop, {}, &w, ',');  // (an engine's own CSV: its headers may hold | and ;)
    if (!csv) return *why = w, false;
    out->listing = s.listing;
    out->total = s.total ? s.total : csv->rows();
    (void)most;
    out->src = std::move(csv);
    return true;
}

// Where the helper left what an object says (mobj in it), what it says.
std::string objects_said(const std::string& csv, const MatFile& objects) {
    constexpr std::string_view kMark = "<blit-object ";
    std::string out;
    for (size_t at = 0; at < csv.size();) {
        const size_t from = csv.find(kMark, at);
        out.append(csv, at, from - at);
        if (from == std::string::npos) break;
        const char* const first = csv.data() + from + kMark.size();
        size_t i = 0;
        const auto n = std::from_chars(first, csv.data() + csv.size(), i);
        const std::string_view rest(n.ptr, csv.data() + csv.size());
        if (n.ec == std::errc() && i < objects.vars.size() && rest.size() > 1 && rest[1] == '>') {
            const MatValue& v = objects.vars[i];
            out += csv_field(rest[0] == 's' ? mat_size(v) : rest[0] == 'c' ? mat_class_name(v) : mat_glance(v));
            at = csv.size() - rest.size() + 2;
        } else {
            out += kMark;
            at = from + kMark.size();
        }
    }
    return out;
}

// A table of one of MATLAB's objects; what is said of one that is not read, otherwise.
bool table_of_object(std::shared_ptr<const MatFile> file, std::string_view name, std::stop_token stop, EngineRead* out, std::string* why) {
    if (file->vars.empty()) return *why = "the object could not be read", false;
    if (auto src = mat_value_table(file, 0)) {
        out->total = src->rows();
        out->src = std::move(src);
        return true;
    }
    const MatValue& v = file->vars[0];
    Said s;
    if (v.note.empty()) s.csv = "Value\n";  // (none in it)
    else s.csv = "MATLAB object,size,what is read\n" + csv_field(mat_class_name(v)) + "," + mat_size(v) + "," +
                 csv_field(v.object.size() == 2 ? "its class and size: the file's MATLAB-only part (#subsystem#) could not be read" : v.note) + "\n";
    return table_from_csv(std::move(s), name, 0, stop, out, why);
}

}  // namespace

// -I keeps the folder blit runs in, and PYTHONPATH, out of what a script
// imports, and the user's own site-packages (pip install --user) with them:
// these are put back, last, where Python itself would have had them (not in
// a virtual environment without the system's packages).
constexpr const char* kUserPackages = R"PY(def _user_packages():
    import os, site, sys
    if sys.prefix != sys.base_prefix:
        try:
            with open(os.path.join(sys.prefix, "pyvenv.cfg")) as f: said = dict((p.strip().lower() for p in l.split("=", 1)) for l in f if "=" in l)
        except (OSError, ValueError): return
        if said.get("include-system-site-packages") != "true": return
    try: folder = site.getusersitepackages()
    except Exception: return
    if os.path.isdir(folder) and folder not in sys.path: site.addsitedir(folder)
_user_packages()
)PY";

bool engine_python(const std::string& host, const std::string& python, const char* script, std::vector<std::string> args, std::stop_token stop, std::string* out, std::string* why, const std::string& what, size_t most) {
    std::vector<std::string> argv = {python, "-I", "-c", std::string(kUserPackages) + script};
    for (std::string& a : args) argv.push_back(std::move(a));
    std::string err;
    int code = 0;
    if (!engine_capture(host, std::move(argv), {}, 300'000, stop, out, &err, &code, why, most)) {
        if (!stop.stop_requested() && why->find("No such file") != std::string::npos) *why = not_installed(python, host);
        return false;
    }
    if (code == 127 || (code != 0 && err.find("not found") != std::string::npos && out->empty() && err.find("blit-") == std::string::npos)) return *why = not_installed(python, host), false;
    if (code != 0) return *why = helper_why(err, host, what), false;
    return true;
}

namespace {

bool python_run(const std::string& host, const std::string& python, std::vector<std::string> args, std::stop_token stop, std::string* out, std::string* why, const std::string& what, size_t most = EngineHear{}.most) {
    return engine_python(host, python, data_helper_py(), std::move(args), stop, out, why, what, most);
}

}  // namespace

std::vector<std::string> workbook_sheets(std::string bytes) {
    Archive zip;
    std::string xml, why;
    if (!archive_read(std::move(bytes), "book.zip", &zip, &why)) return {};
    const auto book = std::ranges::find_if(zip.entries, [](const ArchiveEntry& e) { return e.path == "xl/workbook.xml"; });
    if (book == zip.entries.end() || !archive_take(zip, *book, &xml, &why)) return {};
    std::vector<std::string> out;
    const std::unique_ptr<XmlNode> root = xml_parse(xml);
    const XmlNode* const workbook = root ? root->kid("workbook") : nullptr;
    const XmlNode* const sheets = workbook ? workbook->kid("sheets") : nullptr;
    if (!sheets) return {};
    for (const std::unique_ptr<XmlNode>& s : sheets->kids)
        if (const std::string name = s->attr("name"); s->name == "sheet" && !name.empty()) out.push_back(name);
    return out;
}

namespace {

// A sheet ("": the first) through DuckDB's excel extension, if it is
// already installed: never fetched.
bool duckdb_sheet(const std::string& host, const std::string& there, const std::string& sheet, u64 most, std::stop_token stop, std::string* csv, std::string* why) {
    const std::string from = "read_xlsx(" + sql_text(there) + (sheet.empty() ? std::string() : ", sheet = " + sql_text(sheet)) + ")";
    std::string err;
    int code = 0;
    csv->clear();
    if (!engine_capture(host, {"duckdb", "-csv", "-c", "SET autoinstall_known_extensions=false; LOAD excel; SELECT * FROM " + from + " LIMIT " + std::to_string(most)}, {}, 300'000, stop, csv, &err,
                        &code, why))
        return false;
    if (code == 0) return true;
    *why = sheet.empty() ? "Spreadsheets are read through Python's openpyxl, or DuckDB's excel extension: neither is installed on " + machine_name(host) : "duckdb: " + err.substr(0, err.find('\n'));
    return false;
}

// Whether Python said openpyxl is missing, and DuckDB is there to be asked.
bool duckdb_instead(const std::string& host, const std::string& why) { return why.find("openpyxl") != std::string::npos && !Engine::which(host, "duckdb").empty(); }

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
        // (An Arrow file here is read where it lies, but for those ArrowTable says it cannot.)
        if (!parquet && host.empty()) {
            std::string not_here;
            if (auto t = ArrowTable::open_file(there, &not_here)) {
                out->total = t->rows(), out->engine = "blit";
                out->src = std::move(t);
                return true;
            }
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
            if (!duckdb_instead(host, *why)) return false;
            out->engine = "duckdb";
            Said s;
            if (!duckdb_sheet(host, there, {}, most, stop, &s.csv, why)) return false;
            // (DuckDB does not say which sheets there are: the file does. More than one: their list, as openpyxl gives it.)
            std::string bytes, ignored;
            if (fs_read_whole(host.empty() ? there : remote_prefix(host) + there, &bytes, &ignored, 1ull << 30, stop))
                if (const std::vector<std::string> sheets = workbook_sheets(std::move(bytes)); sheets.size() > 1) {
                    s.listing = true, s.csv = "sheet\n";
                    for (const std::string& sheet : sheets) s.csv += csv_field(sheet) + "\n";
                }
            return table_from_csv(std::move(s), name, most, stop, out, why);
        }
        out->engine = "python";
        return table_from_csv(said(std::move(o)), name, most, stop, out, why);
    }
    if (kind == DataKind::kMat73) {
        if (!python_run(host, python, {"h5list", there}, stop, &o, why, "MAT-files of MATLAB 7.3", kMostSent)) return false;
        out->engine = "python";
        Said s = said(std::move(o));
        if (!s.objects.empty()) {
            MatFile objects;
            if (!mat_read_objects(s.objects, &objects, nullptr, why)) return false;
            s.csv = objects_said(s.csv, objects);
        }
        return table_from_csv(std::move(s), name, most, stop, out, why);
    }
    return *why = "not a file read through an engine", false;
}

bool engine_member(DataKind kind, const std::string& host, const std::string& there, const std::string& python, const std::string& member, u64 page, u64 most, std::stop_token stop,
                   EngineRead* out, u64* pages, std::string* why) {
    std::string o;
    *pages = 1;
    if (kind == DataKind::kSheet) {
        if (!python_run(host, python, {"sheet", there, member, std::to_string(most)}, stop, &o, why, "Spreadsheets")) {
            if (!duckdb_instead(host, *why)) return false;
            Said s;
            if (!duckdb_sheet(host, there, member, most, stop, &s.csv, why)) return false;
            out->engine = "duckdb";
            return table_from_csv(std::move(s), member, most, stop, out, why);
        }
    } else if (kind == DataKind::kMat73) {
        // (A large array in an object is asked for once what the object needs is known.)
        std::string whole;
        for (int round = 0;; ++round) {
            o.clear();
            if (!python_run(host, python, {"h5read", there, member, std::to_string(page), std::to_string(most), whole}, stop, &o, why, "MAT-files of MATLAB 7.3", kMostSent)) return false;
            Said s = said(std::move(o));
            *pages = std::max<u64>(1, s.pages);
            out->engine = "python";
            if (s.objects.empty()) return table_from_csv(std::move(s), member, most, stop, out, why);
            auto objects = std::make_shared<MatFile>();
            std::vector<u32> left_out;
            if (!mat_read_objects(s.objects, objects.get(), &left_out, why)) return false;
            if (!round && !left_out.empty()) {
                for (const u32 i : left_out) whole += (whole.empty() ? "" : ",") + std::to_string(i);
                continue;
            }
            if (s.object) return table_of_object(std::move(objects), member, stop, out, why);
            s.csv = objects_said(s.csv, *objects);
            return table_from_csv(std::move(s), member, most, stop, out, why);
        }
    } else {
        return *why = "it has no parts", false;
    }
    Said s = said(std::move(o));
    *pages = std::max<u64>(1, s.pages);
    out->engine = "python";
    return table_from_csv(std::move(s), member, most, stop, out, why);
}

bool engine_member_npy(const std::string& host, const std::string& there, const std::string& python, const std::string& member, const std::string& out_there, std::stop_token stop,
                       std::string* why, std::string* made) {
    std::string o;
    if (!python_run(host, python, {"h5npy", there, member, out_there}, stop, &o, why, "MAT-files of MATLAB 7.3")) return false;
    if (made) {
        const size_t at = o.rfind("blit-out ");
        *made = at == std::string::npos ? out_there : o.substr(at + 9, o.find('\n', at) == std::string::npos ? std::string::npos : o.find('\n', at) - at - 9);
    }
    return true;
}

}  // namespace blit
