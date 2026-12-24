// HDF5 files, and so netCDF-4's, through h5py where the file is (libhdf5 is
// not linked): a short script asked once for what the file has, then for a
// box of an array's cells at a time, their bytes given back as they are.
#include <algorithm>
#include <mutex>

#include "arraystore.hpp"
#include "base64.hpp"
#include "datafile.hpp"
#include "json.hpp"
#include "remote.hpp"

namespace blit {

namespace {

// (Run as `python -I -c`: what is asked, the file, and for a box or a
// dataset's measure what of it, as JSON.) A line of JSON for each thing in
// the file; a box's bytes as lines of base64, or, for text and records, a
// line of JSON a cell.
const char* const kHelper = R"PY(import sys, json, base64
op, path = sys.argv[1], sys.argv[2]
try:
    import h5py, numpy as np
except ImportError:
    print("blit-missing h5py", file=sys.stderr); sys.exit(3)
def out(o): sys.stdout.write(json.dumps(o) + "\n")
def text(v):
    if v is None: return ""
    if isinstance(v, bytes):
        try: return v.decode("utf-8")
        except Exception: return v.hex()
    if isinstance(v, np.ndarray):
        if v.dtype.kind in "SOU" or v.size <= 64: return ", ".join(text(x) for x in v.ravel()[:64]) + (", ..." if v.size > 64 else "")
        return "%s %s" % (v.dtype, v.shape)
    if isinstance(v, np.void) and v.dtype.names: return "{" + ", ".join(text(v[n]) for n in v.dtype.names) + "}"
    if isinstance(v, np.void): return v.tobytes().hex()
    if isinstance(v, h5py.Reference):
        try: return f[v].name if v else ""
        except Exception: return "a reference"
    if isinstance(v, h5py.Empty): return ""
    return str(v)
FILTERS = {1: ("gzip", 0), 2: ("shuffle", 1), 3: ("fletcher32", 2), 4: ("szip", 0), 5: ("nbit", 0), 6: ("scale-offset", 0), 307: ("bzip2", 0), 32000: ("lzf", 0),
           32001: ("blosc", 0), 32004: ("lz4", 0), 32008: ("bitshuffle", 0), 32013: ("zfp", 0), 32015: ("zstd", 0), 32026: ("blosc2", 0)}
def filters(ds):
    p = ds.id.get_create_plist(); r = []
    for i in range(p.get_nfilters()):
        code, flags, vals, name = p.get_filter(i)
        n, does = FILTERS.get(code, (text(name) or "filter %d" % code, 3))
        r.append({"code": code, "name": n, "does": does, "level": int(vals[0]) if code in (1, 32015) and len(vals) else -1})
    return r
def plugins(ds):
    for x in filters(ds):
        if h5py.h5z.filter_avail(x["code"]): continue
        try: import hdf5plugin
        except ImportError: pass
        if not h5py.h5z.filter_avail(x["code"]):
            print("blit-why packed with %s, whose HDF5 plugin is not there (Python's hdf5plugin has the usual ones)" % x["name"], file=sys.stderr); sys.exit(4)
def raw(t): return h5py.check_enum_dtype(t) is None and t.kind in "fiubcS" and t.str[1:] in ("f2", "f4", "f8", "i1", "i2", "i4", "i8", "u1", "u2", "u4", "u8", "b1", "c8", "c16") or t.kind == "S" and t.itemsize > 0
def kind(t): return "enum" if h5py.check_enum_dtype(t) else "text" if h5py.check_string_dtype(t) else "a reference" if h5py.check_ref_dtype(t) else "lists" if h5py.check_vlen_dtype(t) else str(t)
HIDDEN = {"CLASS", "NAME", "REFERENCE_LIST", "DIMENSION_LIST", "_Netcdf4Dimid", "_Netcdf4Coordinates", "_nc3_strict", "_NCProperties"}
def attrs(o):
    r = []
    for k in o.attrs.keys():
        if k in HIDDEN: continue
        try: r.append([k, text(o.attrs[k])])
        except Exception as e: r.append([k, "(not read: %s)" % e])
    return r
def dims(o):
    r = []
    for i in range(len(o.shape)):
        n = ""
        try:
            d = o.dims[i]; n = d.label or (d[0].name.split("/")[-1] if len(d) else "")
            if not n and i == 0 and len(o.shape) == 1 and o.is_scale: n = o.name.split("/")[-1]
        except Exception: pass
        r.append(n)
    return r
f = h5py.File(path, "r")
if op == "list":
    nc = "_NCProperties" in f.attrs
    def one(name, o):
        global nc
        name = "/" + name.strip("/")
        if not isinstance(o, h5py.Dataset):
            if isinstance(o, h5py.Group): out({"path": name, "kind": "group", "attrs": attrs(o)})
            return
        nc = nc or "_Netcdf4Dimid" in o.attrs
        if text(o.attrs.get("NAME", "")).startswith("This is a netCDF dimension but not a netCDF variable"):
            return out({"path": name, "kind": "dimension", "shape": list(o.shape)})
        j = {"path": name, "kind": "array", "attrs": attrs(o)}
        try:
            if o.shape is None: return out(dict(j, shape=[0], tname="nothing", descr=""))
            t = o.dtype
            j.update(shape=list(o.shape), dims=dims(o), grows=[m is None for m in o.maxshape], chunk=list(o.chunks or []), filters=filters(o))
            j["cache"] = o.id.get_access_plist().get_chunk_cache()[1] if o.chunks else 0
            if t.names: j["fields"] = [[n, t[n].str if raw(t[n]) else "", kind(t[n])] for n in t.names]
            else:
                j["descr"] = t.str if raw(t) else ""; j["tname"] = kind(t)
                if t.kind in "fiu" and raw(t): j["fill"] = text(o.fillvalue)
        except Exception as e: j["why"] = str(e)
        out(j)
    one("/", f)
    f.visititems(one)
    out({"format": "netCDF-4" if nc else "HDF5"})
    sys.exit(0)
ask = json.loads(sys.argv[3])
ds = f[ask["name"]]
if op == "measure":
    r = {"stored": ds.id.get_storage_size()}
    if ds.chunks:
        r["there"] = n = ds.id.get_num_chunks()
        sizes = []
        if n:
            try: ds.id.chunk_iter(lambda c: sizes.append(c.size) if len(sizes) < 1000000 else True)
            except AttributeError:
                for i in range(min(n, 20000)): sizes.append(ds.id.get_chunk_info(i).size)
            if sizes: r["least"], r["most"] = int(min(sizes)), int(max(sizes))
    out(r); sys.exit(0)
plugins(ds)
a = ds[tuple(slice(s, s + c) for s, c in zip(ask["start"], ask["count"]))]
t = ds.dtype
if raw(t):
    b = np.ascontiguousarray(a).tobytes()
    for i in range(0, len(b), 49152): sys.stdout.write(base64.b64encode(b[i:i + 49152]).decode() + "\n")
    sys.exit(0)
names = {v: k for k, v in (h5py.check_enum_dtype(t) or {}).items()}
cells = np.asarray(a, dtype=t).reshape(-1) if t.names else (a.reshape(-1) if isinstance(a, np.ndarray) else [a])
for v in cells:
    if t.names: out([text(v[n]) for n in t.names])
    elif names: out([names.get(int(v), str(v))])
    else: out([text(v)])
)PY";

class HdfStore final : public ArrayStore {
public:
    HdfStore(std::string host, std::string there, std::string python) : host_(std::move(host)), there_(std::move(there)), python_(std::move(python)) {}

    std::string format() const override { return format_; }

    bool open(std::stop_token stop, std::string* why) {
        std::string said;
        if (!ask("list", {}, stop, &said, why)) return false;
        each_line(said, [&](std::string_view line) {
            json::Doc d;
            if (!d.parse(std::string(line))) return;
            const json::Value j = d.root();
            if (j["format"].is_string()) return void(format_ = j["format"].str());
            nodes_.push_back(node(j));
        });
        nodes_done();
        return true;
    }

    bool read(size_t i, const ArrayBox& box, std::stop_token stop, ArrayCells* out, std::string* why) override {
        const ArrayNode& n = nodes_[i];
        out->type = n.type;
        const u64 cells = box.cells();
        if (!cells) return true;
        std::string ask_for = "{\"name\": " + json::quoted(n.path), said;
        for (const auto& [key, list] : {std::pair{"start", &box.start}, std::pair{"count", &box.count}}) {
            ask_for += std::string(", \"") + key + "\": [";
            for (size_t k = 0; k < list->size(); ++k) ask_for += (k ? ", " : "") + std::to_string((*list)[k]);
            ask_for += "]";
        }
        if (!ask("read", ask_for + "}", stop, &said, why)) return false;
        const bool raw = n.type.size && n.type.kind != 'V';
        if (raw) {
            out->bytes.reserve(cells * n.type.size);
            each_line(said, [&](std::string_view line) { out->bytes += from_base64(line); });
            if (out->bytes.size() != cells * n.type.size) return *why = "h5py gave another number of cells than were asked for", false;
            return true;
        }
        const size_t fields = std::max<size_t>(1, n.type.fields.size());
        out->text.reserve(cells * fields);
        each_line(said, [&](std::string_view line) {
            json::Doc d;
            d.parse(std::string(line));
            for (size_t k = 0; k < fields; ++k) out->text.emplace_back(d.root().at(k).str());
        });
        if (out->text.size() != cells * fields) return *why = "h5py gave another number of cells than were asked for", false;
        return true;
    }

    bool measure(size_t i, std::stop_token stop, ArrayStorage* out, std::string* why) override {
        *out = nodes_[i].storage;
        std::string said;
        json::Doc d;
        if (!ask("measure", "{\"name\": " + json::quoted(nodes_[i].path) + "}", stop, &said, why)) return false;
        if (!d.parse(said)) return *why = "h5py's answer could not be read", false;
        for (const auto& [key, to] : {std::pair{"stored", &out->stored}, std::pair{"there", &out->there}, std::pair{"least", &out->least}, std::pair{"most", &out->most}})
            if (const json::Value v = d.root()[key]; v.is_number()) *to = static_cast<u64>(v.integer());
        return true;
    }

    std::string rechunk(size_t i, const std::vector<u64>& chunk, std::string* language) const override {
        *language = "sh";
        const bool netcdf = format_ != "HDF5";
        std::string s;
        for (const u64 c : chunk) s += (s.empty() ? "" : netcdf ? "," : "x") + std::to_string(c);
        if (netcdf) return "nccopy -c " + nodes_[i].path.substr(1) + ":" + s + " in.nc out.nc";
        return "h5repack -l " + nodes_[i].path + ":CHUNK=" + s + " in.h5 out.h5";
    }

private:
    template <class Fn>
    static void each_line(std::string_view s, Fn fn) {
        for (size_t at = 0; at < s.size();) {
            const size_t nl = std::min(s.find('\n', at), s.size());
            if (nl > at) fn(s.substr(at, nl - at));
            at = nl + 1;
        }
    }

    static ArrayNode node(json::Value j) {
        ArrayNode n;
        n.path = j["path"].str();
        const std::string_view kind = j["kind"].str();
        n.kind = kind == "group" ? ArrayNode::kGroup : kind == "dimension" ? ArrayNode::kDimension : ArrayNode::kArray;
        auto numbers = [](json::Value v, std::vector<u64>* out) {
            for (size_t i = 0; i < v.size(); ++i) out->push_back(static_cast<u64>(v.at(i).integer()));
        };
        numbers(j["shape"], &n.shape);
        numbers(j["chunk"], &n.storage.chunk);
        for (json::Value d : j["dims"]) n.dims.emplace_back(d.str());
        for (json::Value g : j["grows"]) n.grows.push_back(g.boolean());
        for (json::Value a : j["attrs"]) n.attrs.emplace_back(a.at(0).str(), a.at(1).str());
        if (j["why"].is_string()) n.attrs.emplace(n.attrs.begin(), "cannot be read", j["why"].str());
        for (json::Value f : j["filters"]) {
            ArrayFilter x;
            x.name = f["name"].str(), x.level = f["level"].integer(-1);
            x.does = static_cast<ArrayFilter::Does>(std::clamp<i64>(f["does"].integer(), 0, 3));
            n.storage.filters.push_back(std::move(x));
        }
        n.storage.cache = static_cast<u64>(j["cache"].integer());
        n.fill = j["fill"].str();
        if (j["fields"].is_array()) {  // (a record: its fields come as text, their types only for the columns)
            n.type.kind = 'V', n.type.name = "record";
            for (json::Value f : j["fields"]) {
                ArrayField x;
                x.name = f.at(0).str();
                if (!f.at(1).str().empty()) x.type = array_type(f.at(1).str());
                else x.type.kind = 'T', x.type.name = f.at(2).str();
                n.type.fields.push_back(std::move(x));
            }
        } else if (n.kind == ArrayNode::kArray) {
            if (!j["descr"].str().empty()) n.type = array_type(j["descr"].str());
            else n.type.kind = 'T', n.type.name = j["tname"].str();
        }
        return n;
    }

    bool ask(const char* what, const std::string& of, std::stop_token stop, std::string* out, std::string* why) const {
        std::vector<std::string> args = {what, there_};
        if (!of.empty()) args.push_back(of);
        if (engine_python(host_, python_, kHelper, std::move(args), stop, out, why, "HDF5 files")) return true;
        if (stop.stop_requested()) why->clear();
        return false;
    }

    std::string host_, there_, python_, format_ = "HDF5";
};

}  // namespace

std::shared_ptr<ArrayStore> hdf_open(const ArrayAsk& ask, std::stop_token stop, std::string* why) {
    std::string host, there = ask.path;
    if (is_remote(ask.path)) split_remote(ask.path, &host, &there);
    auto s = std::make_shared<HdfStore>(host, there, ask.python ? ask.python() : std::string("python3"));
    return s->open(stop, why) ? s : nullptr;
}

}  // namespace blit
