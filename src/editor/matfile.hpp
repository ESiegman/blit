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
// table view reads it as HDF5 (datafile.hpp), but for its newer objects,
// which are handed here (mat_read_objects). MATLAB's newer objects
// (string, datetime, duration, categorical, table: each a reference into
// the file's subsystem, MATLAB's own part, where each object's class and
// properties are) are read from there and shown as MATLAB shows them: a
// string array's text, a datetime's in its format and time zone, a
// categorical's category names, a duration's digits, a table's variables
// as its columns. An object of another class is opened as its properties.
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
    std::vector<u32> object;     // a newer object's reference into the subsystem: its objects' numbers, then its class's
    std::vector<std::string> texts;  // a string's, datetime's, categorical's or duration's elements as MATLAB shows them, column by column; a table's row names
    bool left_out = false;       // its numbers were not sent (mat_read_objects)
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
// at most `most` bytes, and what is read of the whole file (its numbers,
// cells and fields) takes at most about as much: a damaged or hostile
// file's sizes are refused, not allocated.
bool mat_read(std::string_view bytes, MatFile* out, std::string* why, u64 most = 1ull << 31);

// The newer objects of a v7.3 file, whose HDF5 reader (data_helper_py) sends
// them as this format has them, one element after another, little-endian:
// first the subsystem's cells (#subsystem#/MCOS) as one cell array, then each
// object, a reference into them. out->vars: the objects, read as mat_read
// reads them (one whose cells are not there: said in its note). A large
// array may come with its size alone: *left_out, if given, gets the places
// of the cells an object needs that have one. False, and why, if damaged.
bool mat_read_objects(std::string_view elements, MatFile* out, std::vector<u32>* left_out, std::string* why, u64 most = 1ull << 32);

// MATLAB's name for a value's class ("double", "struct", "cell", "char",
// "logical", "int32", "sparse", an object's own).
std::string mat_class_name(const MatValue& v);
// Its size as MATLAB writes it: "3x4", "1x1".
std::string mat_size(const MatValue& v);
// A glance at its value: a scalar's or a short vector's numbers ("[1 2 3]"),
// a row of characters ('text'), else its size and class ("3x4 double").
std::string mat_glance(const MatValue& v);

// Element (or a table's row) i of a value as one cell of a table shows it:
// a number, a row of text, a string in quotes, a cell's item in braces.
std::string mat_cell_text(const MatValue& v, u64 i);

// A datetime (milliseconds since 1970 in UTC, or the wall clock's for one
// with no time zone) as MATLAB's format (its letters: uuuu, MMM, dd, HH, mm,
// ss, SSS, a, eee, z, ...) shows it, in the time zone `tz` ("" none).
std::string mat_datetime_text(double ms, std::string_view format, std::string_view tz);
// A duration as its format shows it ("hh:mm:ss", "dd:hh:mm:ss.SSS", "h", "s").
std::string mat_duration_text(double ms, std::string_view format);

// The table of a file's variables (or of what one opens into), shared with
// the file it is in. Each row: Name, Class, Size, Value. Rows that open
// into another table: open_row.
std::unique_ptr<TableSource> mat_table(std::shared_ptr<const MatFile> file);
// The table one of its variables opens into, a single string or datetime's
// too: null where it has none to show (its note says why, or it is empty).
std::unique_ptr<TableSource> mat_value_table(const std::shared_ptr<const MatFile>& file, size_t var);

}  // namespace blit
