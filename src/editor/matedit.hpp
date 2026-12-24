#pragma once
// One variable of a MAT-file (matfile.hpp reads them all) taken apart so
// that text inside it can be replaced, and the file written with every
// other byte as it was: what the variable holds that is not read here, the
// other variables, and MATLAB's own part at the end, whose place the file's
// header gives (moved with it). Little-endian files of MATLAB 5 to 7.
//
// Nothing here knows about windows or other machines: a file is its bytes.
#include <string>
#include <string_view>
#include <vector>

#include "common.hpp"

namespace blit {

// A value in the variable: where its bytes are, and what is in it.
struct MatNode {
    u8 cls = 0;                       // mxCELL 1, mxSTRUCT 2, mxCHAR 4... (0: an empty value with no class)
    std::vector<u32> dims;
    size_t at = 0, end = 0;           // its element, the tag included, in MatVar::bytes
    std::string name;                 // a variable's
    std::string text;                 // characters, as UTF-8 (a row of them)
    std::vector<std::string> fields;  // a struct's
    std::vector<MatNode> kids;        // a cell array's cells; a struct's values, element by element
    size_t names_at = 0;              // (a struct's field names: the element of their length)

    u64 count() const;
    // A struct element's field; null if it has none of that name.
    const MatNode* field(std::string_view name, u64 element = 0) const;
    // A cell array of rows of characters, or one row, as lines. False: it is something else.
    bool lines(std::vector<std::string>* out) const;
};

struct MatVar {
    MatNode root;
    std::string bytes;           // the variable's element, unpacked
    size_t at = 0, end = 0;      // where it is in the file
    bool packed = false;
};

bool mat_var(std::string_view file, std::string_view name, MatVar* out, std::string* why);

// Lines as a cell array of rows of characters: a row of cells, or a column.
std::string mat_lines_element(const std::vector<std::string>& lines, bool row);

// A value given another (its element's bytes), or, with a field's name, a
// field a struct of one element does not have yet.
struct MatPut {
    const MatNode* node = nullptr;
    std::string element;
    std::string field;
};
bool mat_put(std::string_view file, const MatVar& var, const std::vector<MatPut>& puts, std::string* out, std::string* why);

}  // namespace blit
