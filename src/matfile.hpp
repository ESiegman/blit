#pragma once
// MATLAB's MAT-files (.mat) read for the table view (milestone 25): the
// format of MATLAB 5 to 7 (v5, v6, and v7's compressed variables), the
// one MATLAB writes unless told -v7.3 or -v4. Its variables are listed,
// each with its class, its size and a glance at its value; Enter on one
// opens it: a matrix (numbers, logicals, characters, complex numbers) as a
// table of its rows and columns (an N-D array's pages side by side), a
// struct's fields and a cell array's cells as a list like the variables',
// a struct array's elements as one of those each, a sparse matrix as its
// rows, columns and values. MATLAB 4's files (save -v4: numbers, text and
// sparse matrices) are read too. A v7.3 file (HDF5) is not read here: the
// table view reads it as HDF5 (datafile.hpp). MATLAB's newer objects
// (string, table, datetime: opaque in the file, kept in its subsystem's
// data) are listed, not opened; MATLAB itself shows them (blit's command
// window's workspace, which has MATLAB write them out as plain values).
//
// Nothing here knows about windows or other machines: a file is its bytes.
#include <memory>
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"
#include "table.hpp"

namespace blit {

bool is_mat_path(std::string_view path);  // .mat, any case

// One value of a file: a variable, a field, a cell.
struct MatValue {
    std::string name;            // a variable's name; a field's; "{2,1}" a cell's; "(3)" a struct array's element
    u8 cls = 0;                  // MATLAB's class number (mxDOUBLE_CLASS 6, ...): see mat_class_name
    bool complex = false, logical = false;
    std::vector<u64> dims;       // at least two
    std::vector<double> re, im;  // numbers, logicals and characters' codes, column by column
    std::vector<i64> ints;       // int64 and uint64's, exactly (uint64's as their bits); a sparse matrix's row of each value, then where each column starts
    std::vector<std::string> fields;  // a struct's or an object's
    std::vector<MatValue> kids;  // a cell array's cells; a struct's values, element by element, each element's fields in order
    std::string class_name;      // an object's (and an opaque one's: "string", "table")
    std::string note;            // what could not be read of it, said
    u64 count() const;           // its elements (the product of its dims)
};

struct MatFile {
    std::string header;          // the text at its start ("MATLAB 5.0 MAT-file, Platform: ...")
    std::vector<MatValue> vars;
};

// Whether a file's first bytes (520 of them) are a v7.3 MAT-file's: HDF5,
// after its 512 bytes of MATLAB's header.
bool mat_is_hdf5(std::string_view head);

// The file in `bytes` read: false, and why, if it is not one this reads
// (a v7.3 file, damaged). A compressed variable is unpacked to
// at most `most` bytes.
bool mat_read(std::string_view bytes, MatFile* out, std::string* why, u64 most = 1ull << 31);

// MATLAB's name for a value's class ("double", "struct", "cell", "char",
// "logical", "int32", "sparse", an object's own).
std::string mat_class_name(const MatValue& v);
// Its size as MATLAB writes it: "3x4", "1x1".
std::string mat_size(const MatValue& v);
// A glance at its value: a scalar's or a short vector's numbers ("[1 2 3]"),
// a row of characters ('text'), else its size and class ("3x4 double").
std::string mat_glance(const MatValue& v);

// The table of a file's variables (or of what one opens into), shared with
// the file it is in. Each row: Name, Class, Size, Value. Rows that open
// into another table: open_row.
std::unique_ptr<TableSource> mat_table(std::shared_ptr<const MatFile> file);

}  // namespace blit
