#pragma once
// Data files shown in the table view (tabletabs.hpp) that are not text:
// NumPy's arrays (.npy read here; .npz, a zip of them, listed and each
// read here), and what is read through an engine (engine.hpp) as the
// design has it (docs/research/blit/native-general.md 6.3 to 6.5):
// Parquet, Feather and Arrow through DuckDB's command line (Python with
// pyarrow, polars or pandas where duckdb is not there; an Arrow file here,
// not compressed, read by blit itself: arrowtable.hpp), spreadsheets
// through Python's openpyxl (DuckDB's own excel extension where that is
// already installed), and MATLAB 7.3's MAT-files (HDF5) through a one-shot
// h5py helper (libhdf5 is not linked). Files of arrays in groups (HDF5,
// netCDF, Zarr) are only named here: arraystore.hpp reads them. Each engine runs where the file is: here, or on its
// machine through blit's agent; only the rows asked for cross.
//
// A file of several tables (a .npz's arrays, a MAT-file's variables, a
// workbook's sheets) is first a listing, a row each, and then the one
// chosen. An array of more than two dimensions is shown a slice at a time
// (its last two axes), the slices stepped through by their index.
#include <functional>
#include <memory>
#include <stop_token>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "table.hpp"

namespace blit {

// A .npy's header: what its values are and how they are laid out.
struct NpyHeader {
    std::string descr;          // "<f4", "|u1", "<c16", "|b1", "<U8"
    bool fortran = false;
    std::vector<u64> shape;     // () for a single value
    size_t data_at = 0;         // where its values start
    char kind = 0;              // 'f' 'i' 'u' 'b' 'c' 'U' 'S'
    u32 size = 0;               // bytes a value
    bool swap = false;          // its bytes the other way round from this machine's
    u64 count() const;          // values in all
    std::string shape_text() const;  // "(480, 640, 3)", "(5,)", "()"
};
bool npy_header(std::string_view bytes, NpyHeader* out, std::string* why, bool whole = true);  // (whole: its values all there, else its header alone read)

// A .npy as rows: one dimension a column ("value"); two, its rows and
// columns; more, the slice `page` of its leading axes (pages() of them),
// its last two axes as rows and columns. The bytes are kept (shared: an
// .npz's member, or the whole file's).
class NpyTable final : public TableSource {
public:
    static std::unique_ptr<NpyTable> open(std::shared_ptr<const std::string> bytes, std::string name, u64 page, std::string* why);
    const std::vector<TableColumn>& columns() const override { return cols_; }
    u64 rows() const override { return rows_; }
    void row(u64 r, std::vector<std::string>& out) const override;
    std::string cell(u64 r, u32 c) const override;
    std::string kind() const override;  // ("npy <f4 (2, 3, 4) [1, :, :]")
    u64 pages() const;                  // slices of its leading axes (1 for two dimensions or fewer)
    u64 page() const { return page_; }
    std::string page_name() const;      // "[1, :, :] of (2, 3, 4)"; "" with one
    const NpyHeader& header() const { return h_; }

private:
    NpyTable() = default;
    std::string value(u64 index) const;  // (the value at that place among all of them, as text)
    std::shared_ptr<const std::string> bytes_;
    std::string name_;
    NpyHeader h_;
    u64 page_ = 0, rows_ = 0, ncols_ = 0, base_ = 0;
    std::vector<u64> strides_;  // (each axis's step, in values)
    std::vector<TableColumn> cols_;
};

// A .npz's arrays: name, type, shape, a row each (a listing).
std::unique_ptr<TableSource> npz_listing(const std::string& bytes, std::string* why);
// One of them, its bytes (taken out of the zip).
bool npz_member(const std::string& bytes, const std::string& name, std::string* out, std::string* why);

// What the table view reads through an engine, by the file's name.
enum class DataKind : u8 {
    kNone,
    kNpy,       // .npy
    kNpz,       // .npz
    kColumnar,  // .parquet, .feather, .arrow, .ipc
    kSheet,     // .xlsx, .xlsm
    kArrays,    // .h5, .hdf5, .he5, .nc, .nc4, .zarr (a folder, or zipped): arrays in groups (arraystore.hpp), read a part at a time
    kMat73,     // a .mat of MATLAB 7.3 (HDF5, known by its first bytes)
};
DataKind data_kind(std::string_view path);
bool is_array_folder(const std::string& path);   // a folder here that is a file of arrays (Zarr's: by its name, or by what is in it)
bool array_name_only(const std::string& path);   // a file here named as one of arrays (.nc) that is text instead (G-code's name too)
bool is_data_table_path(std::string_view path);  // any of those but .npy (which may be a picture: data_kind)

// The helper's Python (run as `python -I -c`), for the tests' sight.
const char* data_helper_py();

// What an engine read: a table, or a listing (members: each row a member,
// its name in column 0), and how many rows there were in all (more than
// held: it was cut).
struct EngineRead {
    std::unique_ptr<TableSource> src;
    bool listing = false;
    u64 total = 0;  // (0: not known)
    std::string engine;  // which one read it ("duckdb", "python")
};

// A file of those kinds read on `host` ("" this machine) at `there` (its
// path on that machine): its listing, or its one table (up to `most` rows).
// `python` is the Python to ask (the project's, or "python3").
bool engine_read(DataKind kind, const std::string& host, const std::string& there, const std::string& python, u64 most, std::stop_token stop, EngineRead* out, std::string* why);
// A member of a listing (a MAT-file's variable, a sheet), up to `most` rows; an
// array's slice `page` of its leading axes (*pages: how many).
bool engine_member(DataKind kind, const std::string& host, const std::string& there, const std::string& python, const std::string& member, u64 page, u64 most, std::stop_token stop,
                   EngineRead* out, u64* pages, std::string* why);
// A MAT-file's variable written as a .npy at `out_there` on its machine (to be
// shown as a picture): its slice `page` of the axes before its last two or
// three. `out_there` "@tmp/NAME": NAME in a new folder of its own that the
// machine's Python makes. *made, if given: where it was written.
bool engine_member_npy(const std::string& host, const std::string& there, const std::string& python, const std::string& member, const std::string& out_there, std::stop_token stop,
                       std::string* why, std::string* made = nullptr);

// A program run to its end on `host`, its output and errors kept (the
// workers' way of asking an engine); false with *why if it could not start
// or was stopped. *code its exit status.
[[nodiscard]] bool engine_capture(const std::string& host, std::vector<std::string> argv, const std::string& input, u32 timeout_ms, std::stop_token stop, std::string* out, std::string* err,
                    int* code, std::string* why);

// The same for a script of Python: false, and why, naming the module it said
// was missing ("blit-missing NAME" in its errors, exit 3) or what it said
// itself ("blit-why ..."); `what`: the files it is for ("HDF5 files").
[[nodiscard]] bool engine_python(const std::string& host, const std::string& python, const char* script, std::vector<std::string> args, std::stop_token stop, std::string* out,
                   std::string* why, const std::string& what);

}  // namespace blit
