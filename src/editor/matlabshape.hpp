#pragma once
// The sizes of MATLAB's variables, as far as the code itself tells them: a
// row, a column, a scalar, empty, how many (100, or n: a count by the names
// it is made of), and whether they are on the GPU. An expression's size is
// worked out from its variables' (MatShapes::of); whoever walks the
// statements keeps those (matlabflow.cpp).
#include <map>
#include <string>
#include <string_view>
#include <vector>

#include "matlabcode.hpp"

namespace blit {

// How data is put on the GPU and taken off it, a row for each way of doing it.
struct MatGpu {
    std::string_view to, from;
    bool elementwise;  // arrayfun of its arrays runs on the GPU too
};
const MatGpu* mat_gpu_to(std::string_view name);
const MatGpu* mat_gpu_from(std::string_view name);

struct MatDim {
    enum Kind : u8 { kAny, kOne, kMany } kind = kAny;
    std::string count;  // (kMany: how many, "" not known; a name in it with its version: n#3)
    bool operator==(const MatDim&) const = default;
};

struct MatShape {
    enum Kind : u8 { kAny, kEmpty, kSize } kind = kAny;
    MatDim rows, cols;
    bool turned = false;  // it was made a row or a column on purpose: a transpose, (:), reshape
    bool here = false;    // and in this very expression
    const MatGpu* gpu = nullptr;  // on the GPU, put there this way
    std::string is;       // a scalar's value, as a count
    u32 version = 0;      // (which of its variable's values it is)
    bool operator==(const MatShape&) const = default;

    static MatShape scalar() { return of({MatDim::kOne, {}}, {MatDim::kOne, {}}); }
    static MatShape row(std::string n = {}) { return of({MatDim::kOne, {}}, {MatDim::kMany, std::move(n)}); }
    static MatShape column(std::string n = {}) { return of({MatDim::kMany, std::move(n)}, {MatDim::kOne, {}}); }
    static MatShape empty() {
        MatShape s;
        s.kind = kEmpty;
        return s;
    }
    static MatShape of(MatDim r, MatDim c);
    bool is_scalar() const { return kind == kSize && rows.kind == MatDim::kOne && cols.kind == MatDim::kOne; }
    bool is_row() const { return kind == kSize && rows.kind == MatDim::kOne && cols.kind == MatDim::kMany; }
    bool is_column() const { return kind == kSize && rows.kind == MatDim::kMany && cols.kind == MatDim::kOne; }
};

using MatVars = std::map<std::string, MatShape, std::less<>>;

inline constexpr u32 kMixedVersion = ~0u;  // (one of several values)
// A variable that has one size or the other (two branches, a loop run or not).
MatShape mat_join(const MatShape& a, const MatShape& b);
void mat_join(MatVars& into, const MatVars& other);
// A count as it is written: without its versions.
std::string mat_count_shown(std::string_view count);

class MatShapes {
public:
    virtual ~MatShapes() = default;
    MatVars vars;

    MatShape of(const MatExpr& e);
    // The operator between two sizes; `e`: where (none: not said).
    MatShape together(const MatShape& a, const MatShape& b, const MatExpr* e, std::string_view op, const MatExpr* left, const MatExpr* right);
    std::string count_of(const MatExpr& e) const;  // a scalar expression as a count ("": it cannot be told)

protected:
    // What a check may want to know of, as it is read: a row and a column
    // taken together; a variable's (or a field's) index; a function's call.
    virtual void on_expand(const MatExpr&, std::string_view, const MatExpr&, const MatShape&, const MatExpr&, const MatShape&) {}
    virtual void on_index(const MatExpr&, const MatShape& /* what is indexed */, const std::vector<MatShape>&) {}
    virtual void on_call(const MatExpr&, std::string_view, const std::vector<MatShape>&) {}

private:
    MatShape index(const MatExpr& e, const MatShape& base, std::string_view name, const std::vector<MatShape>& subs) const;
    MatShape call(const MatExpr& e, std::string_view name, const std::vector<MatShape>& args);
    MatShape made(const MatExpr& e, size_t args, const std::vector<MatShape>& shapes, bool square) const;
    MatShape joined(const std::vector<std::vector<MatShape>>& rows) const;
    MatDim dim(const MatExpr& e, const MatShape& s) const;
};

}  // namespace blit
