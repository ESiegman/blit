// Zarr read (zarrstore.hpp).
#include "zarrstore.hpp"

#include <algorithm>
#include <bit>
#include <cmath>
#include <cstdlib>
#include <cstring>
#include <functional>
#include <limits>
#include <list>
#include <map>
#include <mutex>

#include "base64.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "remote.hpp"

namespace blit {

namespace {

constexpr u64 kChunkMost = 2ull << 30;    // (a chunk unpacked, at most)
constexpr u64 kKeptMost = 256ull << 20;   // (chunks kept unpacked, in all)
constexpr size_t kNodesMost = 100'000;
constexpr u64 kMetaMost = 256ull << 20;

std::string joined(const std::string& a, const std::string& b) { return a.empty() ? b : b.empty() ? a : a + "/" + b; }

std::string value_text(json::Value v) {
    if (v.is_string()) return std::string(v.str());
    if (v.is_array()) {
        std::string s;
        for (size_t i = 0; i < v.size(); ++i) s += (i ? ", " : "") + value_text(v.at(i));
        return s;
    }
    std::string s;
    json::dump(s, v);
    return s;
}

std::vector<u64> numbers(json::Value v) {
    std::vector<u64> out;
    for (size_t i = 0; i < v.size(); ++i) out.push_back(static_cast<u64>(std::max<i64>(0, v.at(i).integer())));
    return out;
}

// ---------------------------------------------------------------- types

// Version 3's name for a type.
ArrayType type_v3(json::Value v) {
    const bool named = v.is_object();
    const std::string name(named ? v["name"].str() : v.str());
    const json::Value c = v["configuration"];
    ArrayType t;
    auto numpy = [&](const char* kind, i64 size) { return array_type("|" + std::string(kind) + std::to_string(size)); };
    static constexpr std::pair<std::string_view, std::string_view> kPlain[] = {
        {"bool", "|b1"},    {"int8", "|i1"},    {"int16", "<i2"},   {"int32", "<i4"},   {"int64", "<i8"},     {"uint8", "|u1"},     {"uint16", "<u2"},
        {"uint32", "<u4"},  {"uint64", "<u8"},  {"float16", "<f2"}, {"float32", "<f4"}, {"float64", "<f8"},   {"complex64", "<c8"}, {"complex128", "<c16"}};
    if (const auto p = std::ranges::find(kPlain, name, &std::pair<std::string_view, std::string_view>::first); p != std::end(kPlain)) return array_type(p->second);
    if (name == "string" || name == "variable_length_bytes" || name == "bytes") {
        t.kind = 'T', t.name = "text";
        return t;
    }
    if (name == "fixed_length_utf32") return numpy("U", c["length_bytes"].integer() / 4);
    if (name == "null_terminated_bytes") return numpy("S", c["length_bytes"].integer());
    if (name == "numpy.datetime64" || name == "numpy.timedelta64") {
        const i64 by = c["scale_factor"].integer(1);
        return array_type(std::string(name == "numpy.datetime64" ? "<M8[" : "<m8[") + (by == 1 ? std::string() : std::to_string(by)) + std::string(c["unit"].str()) + "]");
    }
    if (name == "structured" || name == "struct") {
        t.kind = 'V', t.name = "record";
        for (json::Value f : c["fields"]) {
            ArrayField x;
            x.name = f.is_array() ? f.at(0).str() : f["name"].str();
            x.type = type_v3(f.is_array() ? f.at(1) : f["data_type"]);
            x.at = t.size;
            if (!x.type.kind || !x.type.size) return t.kind = 0, t;
            t.size += x.type.size;
            t.fields.push_back(std::move(x));
        }
        if (t.fields.empty()) t.kind = 0;
        return t;
    }
    t.name = name;
    return t;
}

// Version 2's: NumPy's name, or a list of fields ([name, type] each; one with a shape of its own is not read).
ArrayType type_v2(json::Value v) {
    if (!v.is_array()) return array_type(v.str());
    ArrayType t;
    t.kind = 'V', t.name = "record";
    for (json::Value f : v) {
        ArrayField x;
        x.name = f.at(0).str();
        x.type = type_v2(f.at(1));
        x.at = t.size;
        if (!x.type.size || f.size() > 2) return t.kind = 0, t;
        t.size += x.type.size;
        t.fields.push_back(std::move(x));
    }
    if (t.fields.empty()) t.kind = 0;
    return t;
}

void order_bytes(ArrayType* t, bool big) {
    const bool native = (std::endian::native == std::endian::big) == big;
    t->swap = !native && t->size > 1 && t->kind != 'S' && t->kind != 'b';
    for (ArrayField& f : t->fields) order_bytes(&f.type, big);
}

// A number as a half-precision float's bits, the nearest.
u16 half_bits(double d) {
    const u16 sign = std::signbit(d) ? 0x8000 : 0;
    if (std::isnan(d)) return 0x7e00;
    const double a = std::fabs(d);
    if (a >= 65520) return sign | 0x7c00;
    if (a < std::ldexp(1.0, -14)) return static_cast<u16>(sign | static_cast<u16>(std::lrint(std::ldexp(a, 24))));
    int e = 0;
    const double m = std::frexp(a, &e);  // (0.5 to 1; the bits carry into the exponent where they round up)
    return static_cast<u16>(sign | (static_cast<u16>(e + 14) * 1024 + static_cast<u16>(std::lrint((m * 2 - 1) * 1024))));
}

// The fill value as a cell's bytes, in its own order.
std::string fill_bytes(json::Value v, const ArrayType& t, int version) {
    std::string out(t.size, '\0');
    auto put = [&](auto value, size_t at) {
        char b[sizeof value];
        std::memcpy(b, &value, sizeof value);
        if (t.swap) std::reverse(b, b + sizeof b);
        if (at + sizeof b <= out.size()) std::memcpy(out.data() + at, b, sizeof b);
    };
    auto real = [&](json::Value x, size_t size, size_t at) {
        double d = x.number();
        if (x.is_string()) {
            const std::string s(x.str());
            if (s.starts_with("0x")) {  // (its bits)
                const u64 bits = std::strtoull(s.c_str(), nullptr, 16);
                if (size == 2) put(static_cast<u16>(bits), at);
                else if (size == 4) put(static_cast<u32>(bits), at);
                else put(bits, at);
                return;
            }
            d = s == "NaN" ? std::numeric_limits<double>::quiet_NaN() : s == "Infinity" ? std::numeric_limits<double>::infinity() : s == "-Infinity" ? -std::numeric_limits<double>::infinity() : std::strtod(s.c_str(), nullptr);
        }
        if (size == 2) put(half_bits(d), at);
        else if (size == 4) put(static_cast<float>(d), at);
        else put(d, at);
    };
    if (v.type() == json::Type::Null || !v.exists()) return out;
    switch (t.kind) {
        case 'f': real(v, t.size, 0); break;
        case 'c':
            if (v.is_array()) real(v.at(0), t.size / 2, 0), real(v.at(1), t.size / 2, t.size / 2);
            else real(v, t.size / 2, 0);
            break;
        case 'i':
        case 'u':
        case 'M':
        case 'm': {
            // (Read from its text: a double does not hold every one of 64 bits.)
            const std::string s = value_text(v);
            const u64 n = s == "NaT" ? 1ull << 63 : s.starts_with('-') ? static_cast<u64>(std::strtoll(s.c_str(), nullptr, 10)) : std::strtoull(s.c_str(), nullptr, 10);
            if (t.size == 1) put(static_cast<u8>(n), 0);
            else if (t.size == 2) put(static_cast<u16>(n), 0);
            else if (t.size == 4) put(static_cast<u32>(n), 0);
            else put(n, 0);
            break;
        }
        case 'b': out[0] = v.boolean() || v.number() != 0 ? 1 : 0; break;
        case 'S':
        case 'V': {
            const std::string b = version == 2 || t.kind == 'V' ? from_base64(v.str()) : std::string(v.str());
            std::memcpy(out.data(), b.data(), std::min(b.size(), out.size()));
            break;
        }
        default: break;  // ('U': the empty text, the only one written)
    }
    return out;
}

// ---------------------------------------------------------------- codecs

// One codec of either version's list: its row's name, how it is shown.
ChunkCodec codec_of(std::string name, json::Value c, const ArrayType& t, ArrayFilter* shown) {
    if (name.starts_with("numcodecs.")) name.erase(0, 10);
    ChunkCodec k;
    k.name = name, k.type = t;
    shown->name = name;
    shown->does = name == "shuffle" || name == "bitshuffle" ? ArrayFilter::kShuffles
                  : name == "crc32c" || name == "crc32" || name == "adler32" || name == "fletcher32" ? ArrayFilter::kChecks
                  : name == "delta" || name == "fixedscaleoffset" || name == "quantize" ? ArrayFilter::kOther
                                                                                       : ArrayFilter::kPacks;
    if (shown->does == ArrayFilter::kPacks) {
        const json::Value l = c["level"].exists() ? c["level"] : c["clevel"].exists() ? c["clevel"] : json::Value();
        if (l.exists() && (l.integer() || shown->name != "zstd")) shown->level = l.integer();  // (zstd's 0: its own default)
    }
    if (name == "blosc") {
        shown->name = "blosc " + std::string(c["cname"].str());
        const json::Value s = c["shuffle"];
        if (s.is_string() ? s.str() != "noshuffle" : s.integer() != 0) shown->name = std::string(s.is_string() ? s.str() == "bitshuffle" ? "bitshuffle, " : "shuffle, " : s.integer() == 2 ? "bitshuffle, " : "shuffle, ") + shown->name;
    }
    if (name == "shuffle") k.element = static_cast<u32>(std::clamp<i64>(c["elementsize"].integer(4), 1, 1 << 16));
    if (name == "delta") {
        const std::string from(c["dtype"].str()), as(c["astype"].str());
        if (!from.empty()) k.type = array_type(from);
        if (!as.empty() && as != from) k.name = "delta kept as another type";
    }
    return k;
}

bool texts_codec(std::string_view n) { return n == "vlen-utf8" || n == "vlen-bytes"; }

bool codec_reads(const std::vector<ChunkCodec>& codecs, std::string* why) {
    for (const ChunkCodec& c : codecs)
        if (!chunk_codec_known(c.name)) return *why = "its chunks are packed with " + c.name + ", which blit does not unpack", false;
    return true;
}

bool array_v2(json::Value j, ArrayNode* n, ZarrArray* a, std::string* why) {
    a->chunk = numbers(j["chunks"]);
    a->separator = j["dimension_separator"].is_string() ? std::string(j["dimension_separator"].str()) : ".";
    a->type = type_v2(j["dtype"]);
    const size_t nd = a->shape.size();
    for (size_t k = 0; k < nd; ++k) a->order.push_back(static_cast<u32>(j["order"].str() == "F" ? nd - 1 - k : k));
    auto add = [&](json::Value c) {
        const std::string id(c["id"].str());
        if (id.empty()) return;
        if (texts_codec(id)) {
            a->type = {}, a->type.kind = 'T', a->type.name = "text", a->texts = true;
            return;
        }
        ArrayFilter f;
        a->codecs.push_back(codec_of(id, c, a->type, &f));
        n->storage.filters.push_back(std::move(f));
    };
    for (json::Value f : j["filters"]) add(f);
    if (j["compressor"].is_object()) add(j["compressor"]);
    n->type = a->type;
    if (a->type.kind == 0) return *why = "its type (" + (a->type.name.empty() ? value_text(j["dtype"]) : a->type.name) + ") is not read", false;
    return codec_reads(a->codecs, why);
}

bool array_v3(json::Value j, ArrayNode* n, ZarrArray* a, std::string* why) {
    a->type = type_v3(j["data_type"]);
    n->type = a->type;
    const json::Value grid = j["chunk_grid"], names = j["chunk_key_encoding"];
    a->chunk = numbers(grid["configuration"]["chunk_shape"]);
    const bool as_v2 = names["name"].str() == "v2";
    const json::Value sep = names["configuration"]["separator"];
    a->separator = sep.is_string() ? std::string(sep.str()) : as_v2 ? "." : "/";
    if (!as_v2) a->before = "c" + a->separator, a->only_c = true;
    const size_t nd = a->shape.size();
    for (size_t k = 0; k < nd; ++k) a->order.push_back(static_cast<u32>(k));
    if (json::Value d = j["dimension_names"]; d.size() == nd)
        for (json::Value x : d) n->dims.emplace_back(x.str());
    if (grid["name"].str() != "regular") return *why = "its chunks are of uneven sizes (" + std::string(grid["name"].str()) + "), which is not read", false;
    if (!a->type.kind) return *why = "its type (" + a->type.name + ") is not read", false;
    // The codecs: of the array, then the one that makes it bytes, then of the bytes.
    std::function<bool(json::Value, bool)> codecs = [&](json::Value list, bool inner) -> bool {
        for (json::Value c : list) {
            const std::string name(c["name"].str());
            const json::Value cfg = c["configuration"];
            if (name == "bytes" || name == "endian") {
                order_bytes(&a->type, cfg["endian"].str() == "big");
            } else if (texts_codec(name)) {
                a->texts = true;
            } else if (name == "transpose") {
                const json::Value o = cfg["order"];
                std::vector<u32> order;
                for (size_t k = 0; k < nd; ++k) order.push_back(static_cast<u32>(o.is_string() ? (o.str() == "F" ? nd - 1 - k : k) : static_cast<size_t>(o.at(k).integer())));
                std::vector<u32> sorted = order;
                std::ranges::sort(sorted);
                for (size_t k = 0; k < nd; ++k)
                    if (sorted[k] != k) return *why = "its transpose names no such order of axes", false;
                a->order = std::move(order);
            } else if (name == "sharding_indexed") {
                if (inner || !a->codecs.empty() || !std::ranges::is_sorted(a->order)) return *why = "its shards hold shards, or are turned or packed as a whole, which is not read", false;
                a->shard = a->chunk;
                a->chunk = numbers(cfg["chunk_shape"]);
                n->storage.shard = a->shard;
                if (a->chunk.size() != nd) return *why = "its shards' chunks have another number of axes", false;
                for (size_t k = 0; k < nd; ++k)
                    if (!a->chunk[k] || a->shard[k] % a->chunk[k]) return *why = "its shards are not a whole number of chunks", false;
                a->index_first = cfg["index_location"].str() == "start";
                for (json::Value i : cfg["index_codecs"]) {
                    ArrayFilter f;
                    if (i["name"].str() == "bytes" && i["configuration"]["endian"].str() != "big") continue;
                    if (i["name"].str() != "crc32c") return *why = "its shards' index is packed with " + std::string(i["name"].str()) + ", which is not read", false;
                    a->index_codecs.push_back(codec_of("crc32c", {}, a->type, &f));
                }
                if (!codecs(cfg["codecs"], true)) return false;
                if (list.size() > 1) return *why = "its shards are packed as a whole, which is not read", false;
            } else {
                ArrayFilter f;
                a->codecs.push_back(codec_of(name, cfg, a->type, &f));
                n->storage.filters.push_back(std::move(f));
            }
        }
        return true;
    };
    if (!codecs(j["codecs"], false)) return false;
    if ((a->type.kind == 'T') != a->texts) return *why = "its text is packed in a way that is not read", false;
    n->type = a->type;
    return codec_reads(a->codecs, why);
}

}  // namespace

bool zarr_array(int version, std::string_view text, ArrayNode* n, ZarrArray* a, std::string* why) {
    json::Doc d;
    if (!d.parse(std::string(text))) return *why = "its metadata is not JSON (" + d.error_where() + ")", false;
    const json::Value j = d.root();
    n->kind = ArrayNode::kArray;
    n->shape = a->shape = numbers(j["shape"]);
    if (!j["shape"].is_array()) return *why = "its metadata has no shape", false;
    n->storage.file_each = true;
    if (version == 3)
        for (json::Value v : j["attributes"]) n->attrs.emplace_back(v.key(), value_text(v));
    const bool ok = version == 3 ? array_v3(j, n, a, why) : array_v2(j, n, a, why);
    n->storage.chunk = a->chunk;
    if (!ok) return false;
    if (a->chunk.size() != a->shape.size() || std::ranges::find(a->chunk, 0ull) != a->chunk.end()) return *why = "its chunks' shape is not one of the array's", false;
    if (a->type.kind != 'T' && array_product(a->chunk, a->type.size) > kChunkMost) return *why = "its chunks are larger than 2 GB each", false;
    if (a->type.kind == 'T') a->fill = j["fill_value"].is_string() ? std::string(j["fill_value"].str()) : std::string(), n->fill = a->fill;
    else {
        a->fill = fill_bytes(j["fill_value"], a->type, version);
        if (j["fill_value"] && a->type.kind != 'V') n->fill = array_value_text(a->type, a->fill.data());
    }
    return true;
}

namespace {

// ---------------------------------------------------------------- the files

class FolderFiles final : public ZarrFiles {
public:
    explicit FolderFiles(std::string root) : root_(std::move(root)) {}
    Got get(const std::string& key, u64 at, u64 length, bool from_end, std::string* out, std::string* why, std::stop_token stop) override {
        const std::string path = root_ + "/" + key;
        if (from_end) {
            u64 size = 0;
            const Got g = this->size(key, &size);
            if (g != kGot) return *why = "it could not be read", g;
            if (size < length) return *why = "it is cut short", kFailed;
            at = size - length;
        }
        if (fs_read_range(path, at, length, kChunkMost, out, why, stop)) return kGot;
        return stop.stop_requested() || !gone(path) ? kFailed : kMissing;
    }
    Got size(const std::string& key, u64* bytes) override {
        const std::string path = root_ + "/" + key;
        return array_file_size(path, bytes) ? kGot : gone(path) ? kMissing : kFailed;
    }
    std::vector<std::string> folders(const std::string& key) override {
        std::vector<std::string> out;
        for (const FsEntry& e : fs_list(key.empty() ? root_ : root_ + "/" + key))
            if (e.dir && !e.name.starts_with('.')) out.push_back(e.name);
        return out;
    }
    u64 sizes_most() const override { return is_remote(root_) ? 2'000 : 1'000'000; }

private:
    // Not there, while the store itself is (a machine out of reach has neither).
    bool gone(const std::string& path) const { return fs_kind(path) == 0 && fs_kind(root_) == 2; }
    std::string root_;
};

u64 le(std::string_view b, size_t at, size_t n) {
    u64 v = 0;
    for (size_t i = n; i-- > 0;) v = v << 8 | static_cast<u8>(b[at + i]);
    return v;
}

// A zip of a store: its directory read, then each file where it is in it.
class ZipFiles final : public ZarrFiles {
public:
    explicit ZipFiles(std::string path) : path_(std::move(path)) {}
    bool open(std::stop_token stop, std::string* why) {
        u64 size = 0;
        std::string b;
        if (!array_file_size(path_, &size)) return *why = "the file's size could not be read", false;
        const u64 tail = std::min<u64>(size, 22 + 65535 + 20);
        if (!fs_read_range(path_, size - tail, tail, tail, &b, why, stop)) return false;
        size_t end = b.rfind("PK\x05\x06");
        if (end == std::string::npos || end + 22 > b.size()) return *why = "no zip directory at its end", false;
        u64 length = le(b, end + 12, 4), at = le(b, end + 16, 4);
        if (end >= 20 && b.compare(end - 20, 4, "PK\x06\x07") == 0) {  // (zip64's end, found by its locator)
            std::string z;
            if (!fs_read_range(path_, le(b, end - 20 + 8, 8), 56, 56, &z, why, stop)) return false;
            if (z.size() == 56 && z.starts_with("PK\x06\x06")) length = le(z, 40, 8), at = le(z, 48, 8);
        }
        std::string dir;
        if (!fs_read_range(path_, at, length, kMetaMost, &dir, why, stop)) return false;
        for (size_t p = 0; p + 46 <= dir.size() && dir.compare(p, 4, "PK\x01\x02") == 0;) {
            Entry e;
            e.method = static_cast<u16>(le(dir, p + 10, 2));
            e.packed = le(dir, p + 20, 4), e.size = le(dir, p + 24, 4), e.at = le(dir, p + 42, 4);
            const size_t name = le(dir, p + 28, 2), extra = le(dir, p + 30, 2), note = le(dir, p + 32, 2);
            if (p + 46 + name + extra + note > dir.size()) break;
            for (size_t x = p + 46 + name, xe = x + extra; x + 4 <= xe;) {  // (zip64's sizes, where these are full)
                const size_t id = le(dir, x, 2), n = le(dir, x + 2, 2);
                size_t f = x + 4;
                const size_t fe = std::min(xe, f + n);
                if (id == 1)
                    for (u64* v : {&e.size, &e.packed, &e.at})
                        if (*v == 0xFFFFFFFF && f + 8 <= fe) *v = le(dir, f, 8), f += 8;
                x += 4 + n;
            }
            std::string key = dir.substr(p + 46, name);
            p += 46 + name + extra + note;
            if (!key.empty() && key.back() != '/') entries_[std::move(key)] = e;
        }
        // (Zipped with the store's own folder round it: its keys are from there.)
        if (!entries_.empty() && !entries_.contains("zarr.json") && !entries_.contains(".zgroup") && !entries_.contains(".zarray")) {
            const std::string top = entries_.begin()->first.substr(0, entries_.begin()->first.find('/') + 1);
            if (!top.empty() && entries_.rbegin()->first.starts_with(top)) prefix_ = top;
        }
        return true;
    }
    Got get(const std::string& key, u64 at, u64 length, bool from_end, std::string* out, std::string* why, std::stop_token stop) override {
        const auto it = entries_.find(prefix_ + key);
        if (it == entries_.end()) return *why = "there is no such file", kMissing;
        const Entry& e = it->second;
        std::string head;
        if (!fs_read_range(path_, e.at, 30, 30, &head, why, stop)) return kFailed;
        if (head.size() < 30 || !head.starts_with("PK\x03\x04")) return *why = "the zip is damaged", kFailed;
        const u64 data = e.at + 30 + le(head, 26, 2) + le(head, 28, 2);
        if (from_end) {
            if (e.size < length) return *why = "it is cut short", kFailed;
            at = e.size - length;
        }
        at = std::min(at, e.size);
        length = std::min(length, e.size - at);
        if (e.method == 0) return fs_read_range(path_, data + at, length, kChunkMost, out, why, stop) ? kGot : kFailed;
        if (e.method != 8 || e.size > kChunkMost || e.packed > (1ull << 31)) return *why = "packed in the zip in a way that is not read", kFailed;
        std::string z;
        if (!fs_read_range(path_, data, e.packed, kChunkMost, &z, why, stop)) return kFailed;
        std::string raw;
        if (!deflate_undone(z, e.size, &raw)) return *why = "the zip is damaged", kFailed;
        *out = raw.substr(at, length);
        return kGot;
    }
    Got size(const std::string& key, u64* bytes) override {
        const auto it = entries_.find(prefix_ + key);
        if (it == entries_.end()) return kMissing;
        *bytes = it->second.packed;
        return kGot;
    }
    std::vector<std::string> folders(const std::string& key) override {
        std::vector<std::string> out;
        const std::string under = prefix_ + (key.empty() ? key : key + "/");
        for (auto it = entries_.lower_bound(under); it != entries_.end() && it->first.starts_with(under);) {
            const size_t slash = it->first.find('/', under.size());
            if (slash == std::string::npos) {
                ++it;
                continue;
            }
            out.push_back(it->first.substr(under.size(), slash - under.size()));
            it = entries_.lower_bound(it->first.substr(0, slash) + "0");  // ('0' comes right after '/')
        }
        return out;
    }
    u64 sizes_most() const override { return ~0ull; }

private:
    struct Entry {
        u64 at = 0, packed = 0, size = 0;
        u16 method = 0;
    };
    std::string path_, prefix_;
    std::map<std::string, Entry> entries_;
};

}  // namespace

std::shared_ptr<ZarrFiles> zarr_folder(const std::string& path) { return std::make_shared<FolderFiles>(path); }

std::shared_ptr<ZarrFiles> zarr_zip(const std::string& path, std::stop_token stop, std::string* why) {
    auto z = std::make_shared<ZipFiles>(path);
    return z->open(stop, why) ? z : nullptr;
}

namespace {

// ---------------------------------------------------------------- the store

struct Chunk {
    std::string bytes;
    std::vector<std::string> text;
    u64 weight() const {
        u64 n = bytes.size() + 64;
        for (const std::string& t : text) n += t.size() + sizeof t;
        return n;
    }
};

class ZarrStore final : public ArrayStore {
public:
    ZarrStore(std::shared_ptr<ZarrFiles> files) : files_(std::move(files)) {}

    bool open(std::stop_token stop, std::string* why) {
        std::string text;
        ZarrFiles::Got g = files_->get("zarr.json", 0, ~0ull, false, &text, why, stop);
        if (g == ZarrFiles::kFailed) return false;
        if (g == ZarrFiles::kGot) {
            version_ = 3;
            json::Doc d;
            if (!d.parse(text)) return *why = "zarr.json is not JSON (" + d.error_where() + ")", false;
            const json::Value all = d.root()["consolidated_metadata"]["metadata"];
            node_v3("", text);
            if (all.is_object()) {  // (every node's, kept in the one file)
                for (json::Value m : all) {
                    std::string one;
                    json::dump(one, m);
                    node_v3(std::string(m.key()), one);
                }
            } else if (d.root()["node_type"].str() != "array") {
                if (!walk("", 0, stop, why)) return false;
            }
        } else {
            version_ = 2;
            g = files_->get(".zmetadata", 0, ~0ull, false, &text, why, stop);
            if (g == ZarrFiles::kFailed) return false;
            json::Doc d;
            if (g == ZarrFiles::kGot && d.parse(text) && d.root()["metadata"].is_object()) {
                std::map<std::string, std::string> meta;
                for (json::Value m : d.root()["metadata"]) json::dump(meta[std::string(m.key())], m);
                for (const auto& [key, body] : meta) {
                    const size_t slash = key.find_last_of('/');
                    const std::string dir = slash == std::string::npos ? std::string() : key.substr(0, slash), leaf = slash == std::string::npos ? key : key.substr(slash + 1);
                    const auto attrs = meta.find(joined(dir, ".zattrs"));
                    if (leaf == ".zarray" || leaf == ".zgroup") node_v2(dir, leaf == ".zarray", body, attrs == meta.end() ? std::string() : attrs->second);
                }
            } else {
                bool array = false;
                if (!look("", &array, stop, why)) return false;
                if (nodes_.empty()) return *why = "no Zarr store: none of zarr.json, .zgroup and .zarray in it", false;
                if (!array && !walk("", 0, stop, why)) return false;
            }
        }
        // (Each array's own metadata, by its node's path: the tree's order is another.)
        nodes_done();
        return !stop.stop_requested() || (why->clear(), false);
    }

    std::string format() const override { return "Zarr " + std::to_string(version_); }

    bool read(size_t node, const ArrayBox& box, std::stop_token stop, ArrayCells* out, std::string* why) override {
        const auto it = arrays_.find(nodes_[node].path);
        if (it == arrays_.end()) return *why = "not an array", false;
        const ZarrArray& a = it->second.a;
        if (!it->second.why.empty()) return *why = it->second.why, false;
        const size_t nd = a.shape.size();
        const bool texts = a.type.kind == 'T';
        out->type = a.type;
        const u64 cells = box.cells();
        if (texts) out->text.assign(cells, std::string());
        else out->bytes.assign(cells * a.type.size, '\0');
        if (!cells) return true;
        const size_t size = texts ? sizeof(u32) : a.type.size;
        const std::vector<i64> to_step = array_steps(box.count, size);
        // A chunk's steps along the array's axes, in the order it is kept in.
        std::vector<i64> from_step(nd);
        i64 by = static_cast<i64>(size);
        for (size_t k = nd; k-- > 0;) from_step[a.order[k]] = by, by *= static_cast<i64>(a.chunk[a.order[k]]);
        std::vector<u32> places;  // (text: which of the chunk's goes in each cell, copied as numbers are)
        std::vector<u64> c(nd), first(nd), last(nd);
        for (size_t k = 0; k < nd; ++k) c[k] = first[k] = box.start[k] / a.chunk[k], last[k] = (box.start[k] + box.count[k] - 1) / a.chunk[k];
        for (;;) {
            if (stop.stop_requested()) return why->clear(), false;
            std::shared_ptr<const Chunk> chunk;
            if (!chunk_at(a, c, stop, &chunk, why)) return false;
            std::vector<u64> count(nd);
            i64 from = 0, to = 0;
            for (size_t k = 0; k < nd; ++k) {
                const u64 lo = std::max(box.start[k], c[k] * a.chunk[k]), hi = std::min(box.start[k] + box.count[k], (c[k] + 1) * a.chunk[k]);
                count[k] = hi - lo;
                from += static_cast<i64>(lo - c[k] * a.chunk[k]) * from_step[k];
                to += static_cast<i64>(lo - box.start[k]) * to_step[k];
            }
            if (texts) {
                std::vector<u32> of(array_product(a.chunk));
                for (u32 i = 0; i < of.size(); ++i) of[i] = i;
                places.assign(cells, ~0u);
                array_copy(reinterpret_cast<const char*>(of.data()) + from, from_step, reinterpret_cast<char*>(places.data()) + to, to_step, count, size);
                for (u64 i = 0; i < cells; ++i)
                    if (places[i] != ~0u) out->text[i] = !chunk ? a.fill : places[i] < chunk->text.size() ? chunk->text[places[i]] : std::string();
            } else if (chunk) {
                array_copy(chunk->bytes.data() + from, from_step, out->bytes.data() + to, to_step, count, size);
            } else {
                array_copy(a.fill.data(), std::vector<i64>(nd, 0), out->bytes.data() + to, to_step, count, size);
            }
            size_t k = nd;
            while (k > 0) {
                --k;
                if (++c[k] <= last[k]) break;
                c[k] = first[k];
                if (k == 0) return true;
            }
            if (nd == 0) return true;
        }
    }

    bool measure(size_t node, std::stop_token stop, ArrayStorage* out, std::string* why) override {
        *out = nodes_[node].storage;
        const auto it = arrays_.find(nodes_[node].path);
        if (it == arrays_.end() || a_grid(it->second.a).empty() != it->second.a.shape.empty()) return *why = "not an array", false;
        const ZarrArray& a = it->second.a;
        const std::vector<u64> grid = a_grid(a);
        const u64 all = array_product(grid);
        if (all > files_->sizes_most()) return true;  // (too many to ask about: not known)
        u64 stored = 0, there = 0, least = ~0ull, most = 0;
        std::vector<u64> c(grid.size(), 0);
        for (u64 i = 0; i < all; ++i) {
            if (stop.stop_requested()) return why->clear(), false;
            u64 bytes = 0;
            const ZarrFiles::Got g = files_->size(key_of(a, c), &bytes);
            if (g == ZarrFiles::kFailed) return *why = "a chunk's size could not be read", false;
            if (g == ZarrFiles::kGot) stored += bytes, ++there, least = std::min(least, bytes), most = std::max(most, bytes);
            for (size_t k = c.size(); k-- > 0;) {
                if (++c[k] < grid[k]) break;
                c[k] = 0;
            }
        }
        out->stored = stored, out->there = there;
        if (there) out->least = least, out->most = most;
        return true;
    }

    std::string rechunk(size_t node, const std::vector<u64>& chunk, std::string* language) const override {
        *language = "python";
        std::string s;
        for (const u64 c : chunk) s += (s.empty() ? "" : ", ") + std::to_string(c);
        const std::string component = nodes_[node].path == "/" ? std::string() : ", component=\"" + nodes_[node].path.substr(1) + "\"";
        return "import dask.array as da\nda.from_zarr(\"in.zarr\"" + component + ").rechunk((" + s + (chunk.size() == 1 ? ",)" : ")") + ").to_zarr(\"out.zarr\"" + component + ")";
    }

private:
    struct Known {
        ZarrArray a;
        std::string why;  // (why it cannot be read, if it cannot)
    };

    static std::vector<u64> a_grid(const ZarrArray& a) {  // files along each axis
        const std::vector<u64>& f = a.shard.empty() ? a.chunk : a.shard;
        if (f.size() != a.shape.size()) return {};
        std::vector<u64> g;
        for (size_t k = 0; k < f.size(); ++k) g.push_back(f[k] ? (a.shape[k] + f[k] - 1) / f[k] : 0);
        return g;
    }
    static std::string key_of(const ZarrArray& a, const std::vector<u64>& c) {
        std::string s = a.before;
        for (size_t k = 0; k < c.size(); ++k) s += (k ? a.separator : "") + std::to_string(c[k]);
        if (c.empty()) s = a.only_c ? "c" : "0";
        return joined(a.key, s);
    }

    void node_add(const std::string& key, ArrayNode n, ZarrArray a, std::string why) {
        n.path = "/" + key;
        a.key = key;
        if (!why.empty()) n.attrs.emplace(n.attrs.begin(), "cannot be read", why);
        if (n.kind == ArrayNode::kArray) arrays_[n.path] = {std::move(a), std::move(why)};
        nodes_.push_back(std::move(n));
    }
    void node_v3(const std::string& key, const std::string& text) {
        json::Doc d;
        ArrayNode n;
        ZarrArray a;
        std::string why;
        if (d.parse(text) && d.root()["node_type"].str() == "array") {
            zarr_array(3, text, &n, &a, &why);
        } else {
            n.kind = ArrayNode::kGroup;
            for (json::Value v : d.root()["attributes"]) n.attrs.emplace_back(v.key(), value_text(v));
        }
        node_add(key, std::move(n), std::move(a), std::move(why));
    }
    void node_v2(const std::string& key, bool array, const std::string& text, const std::string& attrs) {
        ArrayNode n;
        ZarrArray a;
        std::string why;
        json::Doc d;
        if (d.parse(attrs))
            for (json::Value v : d.root()) {
                if (v.key() == "_ARRAY_DIMENSIONS") {  // (xarray's way of naming the axes)
                    for (json::Value x : v) n.dims.emplace_back(x.str());
                    continue;
                }
                n.attrs.emplace_back(v.key(), value_text(v));
            }
        if (array) zarr_array(2, text, &n, &a, &why);
        else n.kind = ArrayNode::kGroup;
        node_add(key, std::move(n), std::move(a), std::move(why));
    }
    // What is at a key: a node of it, if it is one.
    bool look(const std::string& key, bool* array, std::stop_token stop, std::string* why) {
        std::string text, attrs, w;
        *array = false;
        if (version_ == 3) {
            const ZarrFiles::Got g = files_->get(joined(key, "zarr.json"), 0, kMetaMost, false, &text, why, stop);
            if (g == ZarrFiles::kFailed) return false;
            if (g == ZarrFiles::kGot) node_v3(key, text), *array = nodes_.back().kind == ArrayNode::kArray;
            return true;
        }
        for (const char* leaf : {".zarray", ".zgroup"}) {
            const ZarrFiles::Got g = files_->get(joined(key, leaf), 0, kMetaMost, false, &text, why, stop);
            if (g == ZarrFiles::kFailed) return false;
            if (g == ZarrFiles::kMissing) continue;
            files_->get(joined(key, ".zattrs"), 0, kMetaMost, false, &attrs, &w, stop);
            *array = std::string_view(leaf) == ".zarray";
            node_v2(key, *array, text, attrs);
            break;
        }
        return true;
    }
    bool walk(const std::string& key, int depth, std::stop_token stop, std::string* why) {
        for (const std::string& name : files_->folders(key)) {
            if (stop.stop_requested()) return why->clear(), false;
            if (nodes_.size() >= kNodesMost || depth > 64) return true;
            const std::string at = joined(key, name);
            bool array = false;
            const size_t had = nodes_.size();
            if (!look(at, &array, stop, why)) return false;
            if (nodes_.size() > had && !array && !walk(at, depth + 1, stop, why)) return false;
        }
        return true;
    }

    // A chunk unpacked (null: not written, all the fill value).
    bool chunk_at(const ZarrArray& a, const std::vector<u64>& c, std::stop_token stop, std::shared_ptr<const Chunk>* out, std::string* why) {
        std::string id = a.key;
        for (const u64 k : c) id += "\n" + std::to_string(k);
        {
            std::lock_guard lock(mu_);
            if (const auto it = kept_.find(id); it != kept_.end()) {
                used_.splice(used_.begin(), used_, it->second.at);
                *out = it->second.chunk;
                return true;
            }
        }
        std::string bytes;
        std::string key = key_of(a, c);
        ZarrFiles::Got g;
        if (a.shard.empty()) {
            g = files_->get(key, 0, ~0ull, false, &bytes, why, stop);
        } else {
            std::vector<u64> shard(c.size()), in(c.size()), per(c.size());
            for (size_t k = 0; k < c.size(); ++k) per[k] = a.shard[k] / a.chunk[k], shard[k] = c[k] / per[k], in[k] = c[k] % per[k];
            key = key_of(a, shard);
            std::shared_ptr<const std::string> index;
            g = shard_index(a, key, array_product(per), stop, &index, why);
            if (g == ZarrFiles::kGot) {
                u64 i = 0;
                for (size_t k = 0; k < c.size(); ++k) i = i * per[k] + in[k];
                const u64 at = le(*index, i * 16, 8), length = le(*index, i * 16 + 8, 8);
                if (at == ~0ull && length == ~0ull) g = ZarrFiles::kMissing;
                else g = files_->get(key, at, length, false, &bytes, why, stop);
            }
        }
        if (g == ZarrFiles::kFailed) return *why = why->empty() || stop.stop_requested() ? std::string() : "chunk " + key + ": " + *why, false;
        std::shared_ptr<Chunk> chunk;
        if (g == ZarrFiles::kGot) {
            chunk = std::make_shared<Chunk>();
            const u64 cells = array_product(a.chunk), whole = a.texts ? kChunkMost : cells * a.type.size;
            for (size_t k = a.codecs.size(); k-- > 0;)
                // (Before the last of them is undone it may be a little larger than the chunk: a checksum, say.)
                if (!chunk_unpack(a.codecs[k], &bytes, k ? whole + 4096 : whole, why)) return *why = "chunk " + key + ": " + *why, false;
            if (a.texts) {
                if (!texts(bytes, cells, &chunk->text)) return *why = "chunk " + key + ": damaged", false;
            } else {
                if (bytes.size() != whole) return *why = "chunk " + key + ": " + std::to_string(bytes.size()) + " bytes where " + std::to_string(whole) + " belong", false;
                chunk->bytes = std::move(bytes);
            }
        }
        *out = chunk;
        std::lock_guard lock(mu_);
        if (!kept_.contains(id)) {
            used_.push_front(id);
            const u64 weight = chunk ? chunk->weight() : 64;
            kept_[id] = {chunk, used_.begin(), weight};
            held_ += weight;
            while (held_ > kKeptMost && used_.size() > 1) {
                held_ -= kept_[used_.back()].weight;
                kept_.erase(used_.back());
                used_.pop_back();
            }
        }
        return true;
    }

    // vlen-utf8: how many, then each one's length and bytes.
    static bool texts(const std::string& b, u64 cells, std::vector<std::string>* out) {
        if (b.size() < 4) return false;
        const u64 n = le(b, 0, 4);
        if (n > cells) return false;
        size_t at = 4;
        for (u64 i = 0; i < n; ++i) {
            if (at + 4 > b.size()) return false;
            const u64 length = le(b, at, 4);
            at += 4;
            if (length > b.size() - at) return false;
            out->push_back(b.substr(at, length));
            at += length;
        }
        return true;
    }

    // Where each of a shard's chunks is in it (a pair of numbers each).
    ZarrFiles::Got shard_index(const ZarrArray& a, const std::string& key, u64 chunks, std::stop_token stop, std::shared_ptr<const std::string>* out, std::string* why) {
        {
            std::lock_guard lock(mu_);
            if (const auto it = indexes_.find(key); it != indexes_.end()) return *out = it->second, ZarrFiles::kGot;
        }
        if (chunks > (1u << 27)) return *why = "too many chunks in a shard", ZarrFiles::kFailed;
        const u64 size = chunks * 16 + a.index_codecs.size() * 4;
        std::string b;
        const ZarrFiles::Got g = files_->get(key, 0, size, !a.index_first, &b, why, stop);
        if (g != ZarrFiles::kGot) return g;
        for (size_t k = a.index_codecs.size(); k-- > 0;)
            if (!chunk_unpack(a.index_codecs[k], &b, size, why)) return *why = "its index is " + *why, ZarrFiles::kFailed;
        if (b.size() != chunks * 16) return *why = "its index is cut short", ZarrFiles::kFailed;
        auto kept = std::make_shared<const std::string>(std::move(b));
        std::lock_guard lock(mu_);
        if (indexes_.size() > 256) indexes_.clear();
        indexes_[key] = kept;
        *out = kept;
        return ZarrFiles::kGot;
    }

    struct Kept {
        std::shared_ptr<const Chunk> chunk;
        std::list<std::string>::iterator at;
        u64 weight = 0;
    };
    std::shared_ptr<ZarrFiles> files_;
    int version_ = 2;
    std::map<std::string, Known> arrays_;  // (by path; as opened, and never changed after)
    std::mutex mu_;
    std::map<std::string, Kept> kept_;     // (mu_)
    std::list<std::string> used_;          // (mu_) the latest first
    std::map<std::string, std::shared_ptr<const std::string>> indexes_;  // (mu_)
    u64 held_ = 0;                         // (mu_)
};

}  // namespace

std::shared_ptr<ArrayStore> zarr_store(std::shared_ptr<ZarrFiles> files, std::stop_token stop, std::string* why) {
    auto s = std::make_shared<ZarrStore>(std::move(files));
    return s->open(stop, why) ? s : nullptr;
}

std::shared_ptr<ArrayStore> zarr_open(const ArrayAsk& ask, std::stop_token stop, std::string* why) {
    std::shared_ptr<ZarrFiles> files = fs_kind(ask.path) == 2 ? zarr_folder(ask.path) : zarr_zip(ask.path, stop, why);
    return files ? zarr_store(std::move(files), stop, why) : nullptr;
}

}  // namespace blit
