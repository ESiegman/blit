// The classic netCDF format (netcdf.hpp).
#include "netcdf.hpp"

#include <algorithm>
#include <bit>
#include <cstring>

#include "fsio.hpp"

namespace blit {

namespace {

struct NcType {
    const char* descr;  // (as array_type has it)
    const char* name;   // netCDF's
};
constexpr NcType kTypes[] = {{"", ""}, {"|i1", "byte"}, {"|S1", "char"}, {">i2", "short"}, {">i4", "int"}, {">f4", "float"}, {">f8", "double"},
                             {"|u1", "ubyte"}, {">u2", "ushort"}, {">u4", "uint"}, {">i8", "int64"}, {">u8", "uint64"}};

// The header's bytes, big-endian; `short_` once it asked for more than there is.
struct Cursor {
    std::string_view b;
    int version;
    size_t at = 4;
    bool short_ = false, bad = false;
    // (The first of the two is what it is: what is read after it means nothing.)
    void fail() {
        if (!short_) bad = true;
    }
    void ends() {
        if (!bad) short_ = true;
    }
    u64 be(size_t n) {
        if (at + n > b.size()) return ends(), 0;
        u64 v = 0;
        for (size_t i = 0; i < n; ++i) v = v << 8 | static_cast<u8>(b[at + i]);
        at += n;
        return v;
    }
    u64 count() { return be(version == 5 ? 8 : 4); }
    std::string bytes(u64 n) {  // (padded to four)
        if (n > (1ull << 31)) return fail(), std::string();
        const u64 whole = (n + 3) / 4 * 4;
        if (at + whole > b.size()) return ends(), std::string();
        std::string s(b.substr(at, n));
        at += whole;
        return s;
    }
    bool ok() const { return !short_ && !bad; }
    // A list's tag and how many are in it (0 and 0: none).
    u64 list(u32 tag) {
        const u64 t = be(4), n = count();
        if (ok() && t != tag && (t || n)) fail();
        if (n > (1u << 24)) fail();
        return ok() ? n : 0;
    }
};

void attributes(Cursor& c, std::vector<std::pair<std::string, std::string>>* out) {
    for (u64 n = c.list(12); n > 0 && c.ok(); --n) {
        std::string name = c.bytes(c.count());
        const u64 type = c.be(4), count = c.count();
        if (!c.ok()) return;
        if (type < 1 || type >= std::size(kTypes) || count > (1ull << 28)) return c.fail();
        const ArrayType t = array_type(kTypes[type].descr);
        std::string v = c.bytes(count * t.size), text;
        if (type == 2) text = v.substr(0, v.find('\0'));
        else
            for (u64 i = 0; i < count && (i + 1) * t.size <= v.size(); ++i) text += (i ? ", " : "") + array_value_text(t, v.data() + i * t.size);
        out->emplace_back(std::move(name), std::move(text));
    }
}

// What a variable never written holds, where it does not say (netcdf.h's NC_FILL_*).
std::string fill_of(u64 type) {
    switch (type) {
        case 1: return "-127";
        case 3: return "-32767";
        case 4: return "-2147483647";
        case 5: return "9.96921e+36";
        case 6: return "9.969209968386869e+36";
        case 7: return "255";
        case 8: return "65535";
        case 9: return "4294967295";
        case 10: return "-9223372036854775806";
        case 11: return "18446744073709551614";
        default: return {};
    }
}

class NetcdfStore final : public ArrayStore {
public:
    NetcdfStore(NetcdfHeader h, ArrayReadAt read) : h_(std::move(h)), read_(std::move(read)) {
        // (The nodes are put in a tree's order: each keeps its first byte by its name.)
        for (size_t i = 0; i < h_.nodes.size(); ++i) begins_.emplace_back(h_.nodes[i].path, h_.begin[i]);
        std::ranges::sort(begins_);
        nodes_ = std::move(h_.nodes);
        nodes_done();
    }
    std::string format() const override { return std::string("netCDF (classic") + (h_.version == 2 ? ", 64-bit offsets)" : h_.version == 5 ? ", 64-bit data)" : ")"); }

    bool read(size_t node, const ArrayBox& box, std::stop_token stop, ArrayCells* out, std::string* why) override {
        const ArrayNode& n = nodes_[node];
        out->type = n.type;
        const u64 bytes = array_product(box.count, n.type.size);
        out->bytes.assign(bytes, '\0');
        if (!bytes) return true;
        std::vector<i64> step = array_steps(n.shape, n.type.size);
        if (n.storage.records) step[0] = static_cast<i64>(h_.record_size);
        u64 at = std::ranges::lower_bound(begins_, n.path, {}, &std::pair<std::string, u64>::first)->second;
        for (size_t k = 0; k < box.start.size(); ++k) at += box.start[k] * static_cast<u64>(step[k]);
        // The axes at the end that lie one after another are one run; the runs, then, in the file's order.
        size_t nd = box.count.size();
        u64 run = n.type.size;
        while (nd && step[nd - 1] == static_cast<i64>(run)) run *= box.count[--nd];
        std::vector<u64> i(nd, 0);
        // Runs near one another are read as one piece (and what lies
        // between them dropped): a request each would be slow far away.
        constexpr u64 kGap = 64 << 10, kPiece = 8 << 20;
        std::vector<std::pair<u64, u64>> runs;  // (in the file, in `out`)
        auto flush = [&] {
            if (runs.empty()) return true;
            const u64 from = runs.front().first, length = runs.back().first + run - from;
            std::string piece;
            if (!read_(from, length, &piece, why, stop)) return false;
            for (const auto& [a, o] : runs) {  // (a file cut short: what is not there reads as zeros, as the library has it)
                if (a - from >= piece.size()) break;
                std::memcpy(out->bytes.data() + o, piece.data() + (a - from), std::min<u64>(run, piece.size() - (a - from)));
            }
            runs.clear();
            return true;
        };
        for (u64 o = 0; o < bytes; o += run) {
            u64 a = at;
            for (size_t k = 0; k < nd; ++k) a += i[k] * static_cast<u64>(step[k]);
            if (!runs.empty() && (a > runs.back().first + run + kGap || a + run - runs.front().first > kPiece)) {
                if (!flush()) return false;
                if (stop.stop_requested()) return why->clear(), false;
            }
            runs.emplace_back(a, o);
            for (size_t k = nd; k-- > 0;) {
                if (++i[k] < box.count[k]) break;
                i[k] = 0;
            }
        }
        return flush();
    }

    bool measure(size_t node, std::stop_token, ArrayStorage* out, std::string*) override {
        *out = nodes_[node].storage;
        out->stored = array_product(nodes_[node].shape, nodes_[node].type.size);
        return true;
    }

    // (To chunks, it must be written as netCDF-4.)
    std::string rechunk(size_t node, const std::vector<u64>& chunk, std::string* language) const override {
        const ArrayNode& n = nodes_[node];
        *language = "sh";
        std::string s = "nccopy -k nc4 -d 4 -s -c " + n.name() + ":";
        for (size_t k = 0; k < chunk.size(); ++k) s += (k ? "," : "") + std::to_string(chunk[k]);
        return s + " in.nc out.nc";
    }

private:
    NetcdfHeader h_;
    ArrayReadAt read_;
    std::vector<std::pair<std::string, u64>> begins_;
};

}  // namespace

int netcdf_header(std::string_view b, u64 size, NetcdfHeader* out, std::string* why) {
    if (b.size() < 4 || !b.starts_with("CDF") || (b[3] != 1 && b[3] != 2 && b[3] != 5)) return *why = "not a classic netCDF file", 0;
    NetcdfHeader h;
    h.version = b[3];
    Cursor c{.b = b, .version = h.version};
    const u64 records = c.count();
    const bool open = records == (h.version == 5 ? ~0ull : 0xFFFFFFFFull);  // (a writer still at it, or one that never came back)
    struct Dim {
        std::string name;
        u64 length;
    };
    std::vector<Dim> dims;
    for (u64 n = c.list(10); n > 0 && c.ok(); --n) {
        std::string name = c.bytes(c.count());
        const u64 length = c.count();
        dims.push_back({std::move(name), length});
    }
    ArrayNode root;
    root.kind = ArrayNode::kGroup;
    root.path = "/";
    attributes(c, &root.attrs);
    h.nodes.push_back(std::move(root));
    h.begin.push_back(0);
    u64 of_records = 0, only = 0;
    for (u64 n = c.list(11); n > 0 && c.ok(); --n) {
        ArrayNode v;
        v.path = "/" + c.bytes(c.count());
        const u64 rank = c.count();
        if (rank > 1024) c.fail();
        for (u64 k = 0; k < rank && c.ok(); ++k) {
            const u64 d = c.count();
            if (!c.ok()) break;
            if (d >= dims.size()) {
                c.fail();
                break;
            }
            const bool record = dims[d].length == 0;
            if (record && k) c.fail();  // (only the first may be)
            if (record) v.storage.records = true;
            v.dims.push_back(dims[d].name);
            v.grows.push_back(record);
            v.shape.push_back(dims[d].length);
        }
        attributes(c, &v.attrs);
        const u64 type = c.be(4);
        c.count();  // (its size, which a large one cannot say: worked out below)
        const u64 begin = c.be(h.version == 1 ? 4 : 8);
        if (!c.ok()) break;
        if (type < 1 || type >= std::size(kTypes)) {
            c.fail();
            break;
        }
        v.type = array_type(kTypes[type].descr);
        v.type.name = kTypes[type].name;
        if (const std::string* f = v.attr("_FillValue")) v.fill = *f;
        else v.fill = fill_of(type);
        if (v.storage.records) {
            u64 one = v.type.size;
            for (size_t k = 1; k < v.shape.size(); ++k)
                if (__builtin_mul_overflow(one, v.shape[k], &one)) c.fail();
            only = one;
            h.record_size += (one + 3) / 4 * 4;
            ++of_records;
        }
        h.nodes.push_back(std::move(v));
        h.begin.push_back(begin);
    }
    if (c.bad) return *why = "the netCDF header is damaged", 0;
    if (c.short_) return -1;
    if (of_records == 1) h.record_size = only;  // (one alone is not padded)
    h.records = records;
    if (open) {
        h.records = 0;
        u64 first = ~0ull;
        for (size_t i = 1; i < h.nodes.size(); ++i)
            if (h.nodes[i].storage.records) first = std::min(first, h.begin[i]);
        if (h.record_size && size != ~0ull && size > first) h.records = (size - first) / h.record_size;
    }
    for (ArrayNode& n : h.nodes)
        if (n.storage.records) n.shape[0] = h.records;
    // (Dimensions no variable has: said, as ncdump does.)
    for (const Dim& d : dims) {
        if (std::ranges::any_of(h.nodes, [&](const ArrayNode& n) { return std::ranges::find(n.dims, d.name) != n.dims.end(); })) continue;
        ArrayNode n;
        n.kind = ArrayNode::kDimension;
        n.path = "/" + d.name;
        n.shape.push_back(d.length ? d.length : h.records);
        if (std::ranges::find(h.nodes, n.path, &ArrayNode::path) != h.nodes.end()) continue;
        h.nodes.push_back(std::move(n));
        h.begin.push_back(0);
    }
    *out = std::move(h);
    return 1;
}

std::shared_ptr<ArrayStore> netcdf_store(NetcdfHeader h, ArrayReadAt read) { return std::make_shared<NetcdfStore>(std::move(h), std::move(read)); }

std::shared_ptr<ArrayStore> netcdf_open(const ArrayAsk& ask, std::stop_token stop, std::string* why) {
    auto read = [path = ask.path](u64 at, u64 length, std::string* out, std::string* w, std::stop_token s) { return fs_read_range(path, at, length, ~0ull, out, w, s); };
    NetcdfHeader h;
    for (u64 much = 64 << 10;; much *= 8) {
        std::string head;
        if (!read(0, much, &head, why, stop)) return nullptr;
        const bool all = head.size() < much;
        const int r = netcdf_header(head, all ? head.size() : ~0ull, &h, why);
        if (r == 0) return nullptr;
        if (r > 0) break;
        if (all || much > (1ull << 30)) return *why = "the netCDF header is cut short", nullptr;
    }
    // (The records left uncounted, in a file longer than what was read: counted from its size.)
    bool uncounted = false;
    for (const ArrayNode& n : h.nodes) uncounted |= n.storage.records && h.records == 0;
    if (uncounted) {
        u64 size = 0;
        std::string head;
        if (!array_file_size(ask.path, &size)) return *why = "the file's size could not be read", nullptr;
        if (!read(0, 64 << 10, &head, why, stop)) return nullptr;
        NetcdfHeader again;
        if (netcdf_header(head, size, &again, why) > 0) h = std::move(again);
    }
    return netcdf_store(std::move(h), std::move(read));
}

}  // namespace blit
