// Files of arrays (src/editor/arraystore.hpp): netCDF's three classic
// versions and Zarr's two, files the formats' own libraries wrote
// (tests/arrays/make.py), every cell checked, through each thing a chunk may
// be packed with; damage, and what is not read, said; what a way of reading
// costs and what is advised (chunkadvice.hpp); the tree, the table read a
// part at a time, and the picture (arraytable.hpp). HDF5 is read by h5py:
// tests/drive/data.py.
#include <sys/stat.h>
#include <unistd.h>

#include <atomic>
#include <chrono>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <thread>
#include <vector>

#include "arraytable.hpp"
#include "chunkadvice.hpp"
#include "fsio.hpp"
#include "netcdf.hpp"
#include "zarrstore.hpp"

using namespace blit;

namespace blit {
std::shared_ptr<ArrayStore> hdf_open(const ArrayAsk&, std::stop_token, std::string* why) { return *why = "HDF5 is not in this test", nullptr; }
}  // namespace blit

namespace {

int failed = 0;

void check(const std::string& what, const std::string& got, const std::string& want) {
    if (got == want) return;
    std::printf("FAIL: %s\n    expected %s\n    got      %s\n", what.c_str(), want.c_str(), got.c_str());
    ++failed;
}
void check(const std::string& what, bool ok) { check(what, ok ? "yes" : "no", "yes"); }
void has(const std::string& what, const std::string& all, const std::string& part) {
    if (all.find(part) != std::string::npos) return;
    std::printf("FAIL: %s\n    expected in it %s\n    got            %s\n", what.c_str(), part.c_str(), all.c_str());
    ++failed;
}

std::string slurp(const std::string& path) {
    std::ifstream f(path, std::ios::binary);
    return {std::istreambuf_iterator<char>(f), {}};
}
void spill(const std::string& path, const std::string& bytes) { std::ofstream(path, std::ios::binary) << bytes; }

std::shared_ptr<ArrayStore> opened(const std::string& path, std::string* why = nullptr) {
    std::string w;
    std::shared_ptr<ArrayStore> s = array_store_open({.path = path, .python = {}}, {}, &w);
    if (why) *why = w;
    else check("open " + path, w, "");
    return s;
}
size_t node_at(const ArrayStore& s, const std::string& path) {
    for (size_t i = 0; i < s.nodes().size(); ++i)
        if (s.nodes()[i].path == path) return i;
    std::printf("FAIL: no %s\n", path.c_str());
    ++failed;
    return 0;
}
// A box's cells, as text with spaces between.
std::string cells(ArrayStore& s, const std::string& path, std::vector<u64> start, std::vector<u64> count) {
    ArrayCells c;
    std::string why, out;
    const ArrayBox b{std::move(start), std::move(count)};
    if (!s.read(node_at(s, path), b, {}, &c, &why)) return "not read: " + why;
    for (u64 i = 0; i < b.cells(); ++i) out += (i ? " " : "") + c.cell(i);
    return out;
}
// Every cell of a t... array, which holds its index, and a box across its chunks.
void cube(ArrayStore& s, const std::string& path) {
    const ArrayNode n = s.nodes()[node_at(s, path)];
    if (n.shape.size() != 3) return check(path + " has three axes", n.shape_text(), "(.., .., ..)");
    auto box = [&](const ArrayBox& b) {
        ArrayCells c;
        std::string why;
        if (!s.read(node_at(s, path), b, {}, &c, &why)) return check(path, why, "");
        u64 i = 0, wrong = 0;
        for (u64 x = 0; x < b.count[0]; ++x)
            for (u64 y = 0; y < b.count[1]; ++y)
                for (u64 z = 0; z < b.count[2]; ++z, ++i)
                    wrong += c.cell(i) != std::to_string((b.start[0] + x) * 100 + (b.start[1] + y) * 10 + b.start[2] + z);
        check(path + "'s cells that are wrong", std::to_string(wrong), "0");
    };
    box({{0, 0, 0}, n.shape});
    box({{1, n.shape[1] - 3, 2}, {1, 2, 3}});
}

void netcdf(const std::string& dir) {
    for (const int version : {1, 2, 5}) {
        const std::string name = dir + "/ocean" + std::to_string(version) + ".nc", v = "netCDF version " + std::to_string(version) + ": ";
        const std::shared_ptr<ArrayStore> s = opened(name);
        if (!s) continue;
        has(v + "format", s->format(), "netCDF");
        const std::string* title = s->nodes()[0].attr("title");
        check(v + "the file's title", title ? *title : "none", "A small ocean");
        cube(*s, "/t");
        check(v + "lat", cells(*s, "/lat", {0}, {4}), "-45 -15.5 15.5 45");
        check(v + "a record of one byte, padded", cells(*s, "/flag", {0}, {3}), "1 -2 3");
        check(v + "the raw numbers", cells(*s, "/temp", {0, 0, 0}, {1, 1, 3}), "-999 1 2");
        const ArrayNode& temp = s->nodes()[node_at(*s, "/temp")];
        check(v + "scale and offset", temp.packed && temp.scale == 0.5 && temp.offset == 10 && temp.missing && *temp.missing == -999);
        check(v + "axes", temp.dims_text(), "time (grows), lat, lon");
        check(v + "the record axis grows", temp.grows.size() == 3 && temp.grows[0] && !temp.grows[1]);
        check(v + "kept by record", temp.storage.records);
        check(v + "a dimension no variable has", s->nodes()[node_at(*s, "/spare")].kind == ArrayNode::kDimension);
        // Characters are text along their last axis.
        const ArrayNode& station = s->nodes()[node_at(*s, "/station")];
        ArrayCells c;
        std::string why;
        ArrayBox all{std::vector<u64>(station.shape.size(), 0), station.shape};
        check(v + "station read", s->read(node_at(*s, "/station"), all, {}, &c, &why));
        std::string text;
        for (u64 i = 0; i < all.cells(); ++i) text += c.cell(i);
        has(v + "station", text, "north");
        if (version == 5) check(v + "64 bits, unsigned", cells(*s, "/big", {3}, {1}), "18446744073709551615");
        // Its header a few bytes at a time asks for more, until it is all there.
        const std::string bytes = slurp(name);
        NetcdfHeader h;
        int got = -1;
        size_t n = 8;
        for (; n < bytes.size() && (got = netcdf_header(std::string_view(bytes).substr(0, n), bytes.size(), &h, &why)) == -1; ++n) {}
        check(v + "a header cut short asks for more", std::to_string(got) + (got == 1 && n > 300 ? "" : " at " + std::to_string(n) + ": " + why), "1");
        // A count of records left open is worked out from the file's size.
        std::string open = bytes;
        for (int i = 0; i < (version == 5 ? 8 : 4); ++i) open[static_cast<size_t>(4 + i)] = '\xff';
        check(v + "records not counted", netcdf_header(open, open.size(), &h, &why) == 1 && h.records == 3);
        // Damage: said, never read past.
        for (size_t at = 4; at < std::min<size_t>(bytes.size(), 400); ++at) {
            std::string bad = bytes;
            bad[at] = static_cast<char>(bad[at] ^ 0x7f);
            if (netcdf_header(bad, bad.size(), &h, &why) != 1) continue;
            const std::shared_ptr<ArrayStore> b = netcdf_store(h, [&bad](u64 from, u64 length, std::string* out, std::string* w, std::stop_token) {
                if (from > bad.size() || length > bad.size() - from) return *w = "past the end", false;
                *out = bad.substr(from, length);
                return true;
            });
            for (size_t k = 0; k < b->nodes().size(); ++k)
                if (const ArrayNode& x = b->nodes()[k]; x.kind == ArrayNode::kArray && x.type.kind && x.cells() < 10'000) (void)b->read(k, {std::vector<u64>(x.shape.size(), 0), x.shape}, {}, &c, &why);
        }
    }
}

void zarr2(ArrayStore& s, const std::string& how) {
    check(how + "format", s.format(), "Zarr 2");
    for (const char* t : {"/t_none", "/t_gzip", "/t_zlib", "/t_zstd", "/t_lz4", "/t_big", "/t_f", "/t_delta", "/t_check"}) cube(s, t);
    for (const char* c : {"lz4", "zstd", "blosclz", "zlib"})
        for (int shuffle = 0; shuffle < 3; ++shuffle) cube(s, std::string("/blosc/t_") + c + "_" + std::to_string(shuffle));
    has(how + "a packer with no reader is named", cells(s, "/t_bz2", {0, 0, 0}, {1, 1, 1}), "bz2");
    check(how + "chunks not written are the fill value", cells(s, "/sub/t_half", {1, 0}, {2, 6}), "10 11 12 -1.5 -1.5 -1.5 -1.5 -1.5 -1.5 -1.5 -1.5 -1.5");
    check(how + "axes xarray named", s.nodes()[node_at(s, "/sub/t_half")].dims_text(), "y, x");
    const std::string when = cells(s, "/when", {0}, {3});
    has(how + "a date", when, "2024-02-29");
    has(how + "one before 1970", when, "23:59:59.5");
    check(how + "text of any length", cells(s, "/words", {0}, {3}), "one  drei\xC3\x9F");
    ArrayStorage m;
    std::string why;
    check(how + "measured", s.measure(node_at(s, "/sub/t_half"), {}, &m, &why));
    check(how + "chunks there, bytes", std::to_string(m.there) + " " + std::to_string(m.stored), "1 24");
}

void zarr3(ArrayStore& s, const std::string& how) {
    check(how + "format", s.format(), "Zarr 3");
    for (const char* t : {"/t_zstd", "/t_gzip", "/t_turned", "/t_big", "/t_check", "/t_shards", "/t_blosc"}) cube(s, t);
    check(how + "axes", s.nodes()[node_at(s, "/t_zstd")].dims_text(), "time, lat, lon");
    check(how + "a shard's chunks not written", cells(s, "/deep/t_shards_part", {0, 0}, {1, 4}), "0 1 nan nan");
    check(how + "a shard not written", cells(s, "/deep/t_shards_part", {3, 0}, {1, 2}), "nan nan");
    check(how + "text of any length", cells(s, "/deep/words", {0}, {3}), "one  drei\xC3\x9F");
    const ArrayStorage& st = s.nodes()[node_at(s, "/t_shards")].storage;
    check(how + "shards", st.shard == std::vector<u64>{2, 4, 6} && st.chunk == std::vector<u64>{1, 2, 3});
}

// The store in a zip, put in a folder.
void unzipped(const std::string& zip, const std::string& folder) {
    std::string why;
    const std::shared_ptr<ZarrFiles> z = zarr_zip(zip, {}, &why);
    if (!z) return check("the zip " + zip, why, "");
    std::vector<std::string> todo{""};
    while (!todo.empty()) {
        const std::string at = todo.back();
        todo.pop_back();
        if (std::string err; !fs_mkdirs(folder + "/" + at, &err)) return check("a folder", err, "");
        for (const std::string& d : z->folders(at)) todo.push_back(at.empty() ? d : at + "/" + d);
        // (Its files: those a store may have there, asked for by name.)
        std::vector<std::string> names = {"zarr.json", ".zgroup", ".zarray", ".zattrs", ".zmetadata"};
        for (int i = 0; i < 6; ++i) {
            names.push_back(std::to_string(i));
            for (int j = 0; j < 6; ++j) {
                names.push_back(std::to_string(i) + "." + std::to_string(j));
                for (int k = 0; k < 6; ++k) names.push_back(std::to_string(i) + "." + std::to_string(j) + "." + std::to_string(k));
            }
        }
        for (const std::string& n : names) {
            std::string bytes;
            const std::string key = at.empty() ? n : at + "/" + n;
            if (u64 size = 0; z->size(key, &size) == ZarrFiles::kGot && z->get(key, 0, ~0ull, false, &bytes, &why, {}) == ZarrFiles::kGot) spill(folder + "/" + key, bytes);
        }
    }
}

void zarr(const std::string& dir, const std::string& tmp) {
    if (const auto s = opened(dir + "/two.zarr.zip")) zarr2(*s, "Zarr 2, a zip: ");
    if (const auto s = opened(dir + "/three.zarr.zip")) zarr3(*s, "Zarr 3, a zip: ");
    unzipped(dir + "/two.zarr.zip", tmp + "/two.zarr");
    unzipped(dir + "/three.zarr.zip", tmp + "/three.zarr");
    if (const auto s = opened(tmp + "/two.zarr")) zarr2(*s, "Zarr 2, a folder: ");
    if (const auto s = opened(tmp + "/three.zarr")) zarr3(*s, "Zarr 3, a folder: ");
    // A chunk that has changed: its checksum, or its packer, says so.
    const std::string chunk = tmp + "/three.zarr/t_check/c/0/0/0";
    std::string bytes = slurp(chunk);
    check("the chunk is there", bytes.size() > 20);
    if (bytes.size() > 20) {
        bytes[10] = static_cast<char>(bytes[10] ^ 1);
        spill(chunk, bytes);
        if (const auto s = opened(tmp + "/three.zarr")) has("a damaged chunk", cells(*s, "/t_check", {0, 0, 0}, {1, 1, 1}), "not read: ");
    }
    // Every packer, its chunk cut short or changed: an error or wrong numbers, never a crash.
    for (const char* t : {"t_gzip", "t_zlib", "t_zstd", "t_lz4", "t_delta", "t_check", "blosc/t_lz4_1", "blosc/t_zstd_2", "blosc/t_blosclz_1", "blosc/t_zlib_0"}) {
        const std::string at = tmp + "/two.zarr/" + t + "/0.0.0", whole = slurp(at);
        check(std::string(t) + "'s chunk is there", !whole.empty());
        for (size_t k = 0; k < std::min<size_t>(whole.size(), 60); ++k)
            for (const bool cut : {true, false}) {
                std::string bad = cut ? whole.substr(0, k) : whole;
                if (!cut) bad[k] = static_cast<char>(bad[k] ^ 0xff);
                spill(at, bad);
                if (const auto s = opened(tmp + "/two.zarr")) {
                    const std::string got = cells(*s, std::string("/") + t, {0, 0, 0}, {2, 4, 3});
                    if (cut) has(std::string(t) + " cut to " + std::to_string(k), got, "not read: ");
                }
            }
        spill(at, whole);
    }
    std::string why;
    std::string err;
    check("an empty folder made", fs_mkdirs(tmp + "/none.zarr", &err));
    check("a folder that is none", !opened(tmp + "/none.zarr", &why));
    has("why", why, "zarr.json");
    spill(tmp + "/text.nc", "G21 G90\nG0 X10\n");
    check("a .nc that is none", !opened(tmp + "/text.nc", &why));
    has("why", why, "netCDF, HDF5 or Zarr");
}

ArrayNode node_of(std::vector<u64> shape, std::vector<u64> chunk) {
    ArrayNode n;
    n.path = "/x";
    n.shape = std::move(shape);
    n.type = array_type("<f4");
    n.storage.chunk = std::move(chunk);
    for (size_t k = 0; k < n.shape.size(); ++k) n.dims.push_back(k == 0 ? "time" : k == 1 ? "lat" : "lon");
    return n;
}

void advice() {
    // A map a chunk: a map is one chunk, a place through time one of every map.
    const ArrayNode maps = node_of({8760, 721, 1440}, {1, 721, 1440});
    const AccessCost map = access_cost(maps, maps.storage.chunk, {false, true, true}), time = access_cost(maps, maps.storage.chunk, {true, false, false});
    check("a map", std::to_string(map.pieces) + " " + array_number_text(map.times()), "1 1");
    check("through time: chunks", std::to_string(time.pieces), "8760");
    check("through time: unpacked for each wanted", std::to_string(static_cast<u64>(time.times())), std::to_string(721 * 1440));
    std::string all;
    for (const std::string& a : chunk_advice(maps, maps.storage)) all += a + "\n";
    has("what they suit", all, "Its chunks suit reading **one time, all lat, lon**");
    has("what costs most", all, "**along time**: 8,760 chunks");
    const std::vector<u64> both = chunks_for(maps, {true, true, true});
    const double bytes = static_cast<double>(both[0] * both[1] * both[2] * 4);
    check("chunks for every way are about a megabyte", bytes > 0.5e6 && bytes < 4e6);
    const u64 worst = access_cost(maps, both, {true, false, false}).unpacked;
    check("and cost through time far less", worst < time.unpacked / 50);
    // Many small ones; one larger than the library keeps; well packed or not.
    all.clear();
    for (const std::string& a : chunk_advice(node_of({100'000, 100}, {10, 10}), node_of({}, {10, 10}).storage)) all += a + "\n";
    has("tiny chunks", all, "100,000 chunks of only 400 bytes");
    ArrayNode large = node_of({4096, 4096}, {1024, 1024});
    large.storage.cache = 1 << 20;
    large.storage.filters = {{ArrayFilter::kPacks, "gzip", 9}};
    large.storage.stored = 4096ull * 4096 * 4 - 100, large.storage.there = 16;
    all.clear();
    for (const std::string& a : chunk_advice(large, large.storage)) all += a + "\n";
    has("a chunk the cache cannot hold", all, "rdcc_nbytes=8388608");
    has("packing that brings nothing", all, "saves next to nothing");
    has("gzip 9", all, "gzip 9 takes far longer");
    const std::string page = array_page(large, "HDF5", large.storage, "h5repack", "sh");
    has("the page's table", page, "| Chunks |");
    has("the page's command", page, "```sh\nh5repack\n```");
    // In one piece, a column is a read for each row.
    has("one piece, a column", array_page(node_of({5000, 5000}, {}), "netCDF", {}, "", ""), "| 5,000 | ");
}

// An array of any size whose cells are worked out, that counts what is read of it.
class MadeUp final : public ArrayStore {
public:
    MadeUp() {
        nodes_.resize(1);
        nodes_[0].path = "/";
        nodes_[0].kind = ArrayNode::kGroup;
        ArrayNode n;
        n.path = "/huge";
        n.shape = {5, 1'000'000'000'000, 30'000};
        n.type = array_type("<i8");
        n.storage.chunk = {1, 100, 100};
        nodes_.push_back(n);
        nodes_done();
    }
    std::string format() const override { return "made up"; }
    bool read(size_t, const ArrayBox& b, std::stop_token, ArrayCells* out, std::string* why) override {
        cells += b.cells();
        most = std::max(most.load(), b.cells());
        if (broken >= b.start[1] && broken < b.start[1] + b.count[1]) return *why = "a bad sector", false;
        out->type = nodes_[1].type;
        for (u64 r = 0; r < b.count[1]; ++r)
            for (u64 c = 0; c < b.count[2]; ++c) {
                const i64 v = static_cast<i64>((b.start[1] + r) * 7 + b.start[2] + c);
                out->bytes.append(reinterpret_cast<const char*>(&v), 8);
            }
        return true;
    }
    bool measure(size_t, std::stop_token, ArrayStorage*, std::string*) override { return true; }
    std::string rechunk(size_t, const std::vector<u64>&, std::string*) const override { return {}; }
    std::atomic<u64> cells = 0, most = 0;
    u64 broken = ~0ull;
};

void tables(const std::string& dir) {
    std::string why;
    if (const auto s = opened(dir + "/two.zarr.zip")) {
        const ArrayTree tree(s);
        std::vector<std::string> row;
        u64 sub = ~0ull;
        for (u64 r = 0; r < tree.rows(); ++r)
            if (s->nodes()[tree.node(r)].path == "/sub") sub = r;
        check("the tree names its groups", sub != ~0ull);
        if (sub != ~0ull) {
            tree.row(sub, row);
            has("a group open", row[0], "\xE2\x96\xBE");
            const auto folded = tree.toggled(sub);
            check("folded, one row less", folded->rows() == tree.rows() - 1);
            check("and back", folded->toggled(sub)->rows() == tree.rows());
        }
        // A record's fields side by side.
        ArrayView v;
        check("a view of records", array_view(s, node_at(*s, "/rec"), 0, false, &v, &why));
        const auto t = ArrayTable::open(v, {}, {}, &why);
        check("records", t && t->columns().size() == 2 && t->columns()[1].name == "x" && t->cell(1, 0) == "3" && t->cell(1, 1) == "4.5");
    }
    if (const auto s = opened(dir + "/ocean2.nc")) {
        ArrayView v;
        check("a view", array_view(s, node_at(*s, "/temp"), 2, false, &v, &why));
        check("a slice for each of its first axis", std::to_string(v.pages), "3");
        check("where it is", v.place(), "/temp [time 2, :, :] (degC)");
        const auto t = ArrayTable::open(v, {}, {}, &why);
        check("scaled", t ? t->cell(1, 3) : why, "116.5");  // ((200 + 10 + 3) * 0.5 + 10)
        check("a view as stored", array_view(s, node_at(*s, "/temp"), 0, true, &v, &why));
        const auto raw = ArrayTable::open(v, {}, {}, &why);
        check("as stored", raw ? raw->cell(0, 0) : why, "-999");
        check("a view of the first", array_view(s, node_at(*s, "/temp"), 0, false, &v, &why));
        const auto first = ArrayTable::open(v, {}, {}, &why);
        check("a missing value is empty", first ? first->cell(0, 0) : why, "");
        std::string npy, said;
        check("a picture", array_picture(v, 0, 0, {}, &npy, &said, &why));
        has("its shape", npy.substr(0, 128), "'shape': (4, 5)");
        check("all of it", said, "");
    }
    // Far larger than memory: only what is asked for is read, and never waited for where it is drawn.
    const auto huge = std::make_shared<MadeUp>();
    ArrayView v;
    check("a view of the huge", array_view(huge, 1, 0, false, &v, &why));
    check("its width in parts", std::to_string(v.pages) + " " + std::to_string(v.cols), "10 20000");
    std::atomic<int> told = 0;
    const auto t = ArrayTable::open(v, [&] { ++told; }, {}, &why);
    if (!t) return check("the huge", why, "");
    check("its rows", std::to_string(t->rows()), "1000000000000");
    check("the first cell", t->cell(1, 2), "9");
    const u64 far = 999'999'999'990;
    check("one far away is empty at first", t->cell(far, 5), "");
    for (int i = 0; i < 500 && !told; ++i) std::this_thread::sleep_for(std::chrono::milliseconds(10));
    check("then it is there", t->cell(far, 5), std::to_string(far * 7 + 5));
    check("little was read", huge->cells < 1'000'000);
    const auto waiting = t->waiting({});
    check("a job waits for its cells", waiting->cell(123'456'789, 7), std::to_string(123'456'789ull * 7 + 7));
    check("a part at a time", huge->most <= 4'000'000);
    huge->broken = 5'000'000'500;
    (void)waiting->cell(5'000'000'500, 0);
    check("why one could not be read", waiting->trouble(), "a bad sector");
    std::string npy, said;
    huge->broken = ~0ull;
    check("a part of it as a picture", array_picture(v, far, 19'999, {}, &npy, &said, &why));
    has("said which", said, "of 1000000000000");
    check("no larger than a picture may be", npy.size() <= 4096ull * 4096 * 8 + 256);
}

}  // namespace

int main(int argc, char** argv) {
    if (argc < 2) return std::printf("arraystore_test FOLDER (tests/arrays)\n"), 2;
    const std::string dir = argv[1];
    const char* t = std::getenv("TMPDIR");
    std::string tmp = std::string(t && *t ? t : "/tmp") + "/blit-arrays-XXXXXX";
    if (!mkdtemp(tmp.data())) return std::printf("no temporary folder\n"), 1;
    netcdf(dir);
    zarr(dir, tmp);
    advice();
    tables(dir);
    std::error_code gone;
    std::filesystem::remove_all(tmp, gone);
    if (failed) std::printf("%d failed\n", failed);
    else std::printf("arraystore: all passed\n");
    return failed ? 1 : 0;
}
