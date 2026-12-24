#include "matlabshape.hpp"

#include <algorithm>
#include <charconv>
#include <cmath>
#include <cstdlib>
#include <optional>

namespace blit {

namespace {

template <size_t N>
bool one_of(std::string_view s, const std::string_view (&list)[N]) { return std::ranges::find(list, s) != std::end(list); }

// What gives back an array of its first argument's size.
constexpr std::string_view kKeeps[] = {
    "abs", "sqrt", "exp", "expm1", "log", "log2", "log10", "log1p", "sin", "cos", "tan", "asin", "acos", "atan", "sinh", "cosh", "tanh", "sind", "cosd", "tand",
    "deg2rad", "rad2deg", "round", "floor", "ceil", "fix", "real", "imag", "conj", "angle", "sign", "gamma", "gammaln", "erf", "erfc", "sinc",
    "double", "single", "int8", "int16", "int32", "int64", "uint8", "uint16", "uint32", "uint64", "logical", "not", "uminus", "uplus",
    "isnan", "isinf", "isfinite", "cumsum", "cumprod", "cummax", "cummin", "sort", "flip", "fliplr", "flipud", "circshift", "detrend", "fft", "ifft", "fftshift",
    "ifftshift", "movmean", "movmedian", "movsum", "movmax", "movmin", "movstd", "smoothdata", "normalize", "unwrap", "isspace", "gradient", "full"};
// Elementwise of two arrays: they expand as the operators do.
constexpr std::string_view kPairs[] = {"max", "min", "atan2", "hypot", "mod", "rem", "plus", "minus", "times", "rdivide", "ldivide", "power", "eq", "ne", "lt", "le",
                                       "gt", "ge", "and", "or", "xor", "bitand", "bitor", "bitxor"};
constexpr std::string_view kMakes[] = {"zeros", "ones", "rand", "randn", "nan", "NaN", "inf", "Inf", "true", "false", "cell", "eye", "strings"};
constexpr std::string_view kSums[] = {"sum", "prod", "mean", "median", "mode", "any", "all"};
constexpr std::string_view kScalars[] = {"numel", "length", "ndims", "isempty", "nnz", "norm", "dot", "trace", "det", "rank", "isscalar", "isvector", "isrow", "iscolumn",
                                         "ismatrix", "isfield", "ischar", "isstruct", "iscell", "isnumeric", "islogical", "isreal", "toc", "tic", "struct", "nargin", "nargout"};
// (Names that are a number unless something else has the name.)
constexpr std::string_view kValues[] = {"pi", "eps", "Inf", "inf", "NaN", "nan", "true", "false", "i", "j", "e", "nargin", "nargout", "realmax", "realmin"};
constexpr MatGpu kGpus[] = {{"gpuArray", "gather", true}, {"oclArray", "ocl_to_octave", false}};

std::optional<double> number(const MatExpr& e) {
    if (e.is(MatExpr::kUnary, "-") && !e.kids.empty()) {
        const std::optional<double> v = number(e.kids[0]);
        return v ? std::optional(-*v) : v;
    }
    if (e.kind != MatExpr::kNumber || e.text.empty() || e.text.starts_with("0x") || e.text.starts_with("0b") || e.text.ends_with("i") || e.text.ends_with("j")) return {};
    return std::strtod(e.text.c_str(), nullptr);
}
bool whole(double v) { return v >= 0 && v < 1e15 && v == std::floor(v); }
std::string count_text(double v) { return std::to_string(static_cast<long long>(v)); }

MatDim times(const MatDim& a, const MatDim& b) {
    if (a.kind == MatDim::kAny || b.kind == MatDim::kAny) return {};
    if (a.kind == MatDim::kOne) return b;
    if (b.kind == MatDim::kOne) return a;
    return {MatDim::kMany, {}};
}

}  // namespace

const MatGpu* mat_gpu_to(std::string_view name) {
    const auto it = std::ranges::find(kGpus, name, &MatGpu::to);
    return it == std::end(kGpus) ? nullptr : it;
}
const MatGpu* mat_gpu_from(std::string_view name) {
    const auto it = std::ranges::find(kGpus, name, &MatGpu::from);
    return it == std::end(kGpus) ? nullptr : it;
}

MatShape MatShape::of(MatDim r, MatDim c) {
    MatShape s;
    s.kind = kSize, s.rows = std::move(r), s.cols = std::move(c);
    return s;
}

std::string mat_count_shown(std::string_view count) {
    std::string out;
    for (size_t i = 0; i < count.size(); ++i) {
        if (count[i] != '#') {
            out += count[i];
            continue;
        }
        while (i + 1 < count.size() && count[i + 1] >= '0' && count[i + 1] <= '9') ++i;
    }
    return out;
}

MatShape mat_join(const MatShape& a, const MatShape& b) {
    if (a == b) return a;
    MatShape s;
    const auto dim = [](const MatDim& x, const MatDim& y) {
        MatDim d;
        if (x.kind == y.kind) d.kind = x.kind, d.count = x.count == y.count ? x.count : std::string();
        return d;
    };
    if (a.kind == MatShape::kSize && b.kind == MatShape::kSize) s = MatShape::of(dim(a.rows, b.rows), dim(a.cols, b.cols));
    else if (a.kind == MatShape::kEmpty && (b.is_row() || b.is_column())) s = b;  // (nothing yet, or filled in: which way it lies is known)
    else if (b.kind == MatShape::kEmpty && (a.is_row() || a.is_column())) s = a;
    else if (a.kind == MatShape::kEmpty && b.kind == MatShape::kEmpty) s.kind = MatShape::kEmpty;
    if (a.kind != b.kind) s.rows.count.clear(), s.cols.count.clear();
    s.turned = a.turned || b.turned, s.here = false;
    s.gpu = a.gpu && b.gpu ? a.gpu : nullptr;
    s.is = a.is == b.is ? a.is : std::string();
    s.version = a.version == b.version ? a.version : kMixedVersion;
    return s;
}

void mat_join(MatVars& into, const MatVars& other) {
    for (const auto& [name, shape] : other) {
        const auto [it, fresh] = into.emplace(name, shape);
        if (!fresh) it->second = mat_join(it->second, shape);
    }
}

std::string MatShapes::count_of(const MatExpr& e) const {
    if (const std::optional<double> v = number(e)) return whole(*v) ? count_text(*v) : std::string();
    if (e.kind == MatExpr::kName) {
        const auto it = vars.find(e.text);
        if (it == vars.end() || it->second.version == kMixedVersion) return {};
        if (!it->second.is.empty()) return it->second.is;
        return it->second.kind == MatShape::kAny || it->second.is_scalar() ? e.text + "#" + std::to_string(it->second.version) : std::string();
    }
    const std::string_view f = e.callee();
    if ((f == "numel" || f == "length") && e.args() == 1 && e.kids[1].kind == MatExpr::kName) {
        const auto it = vars.find(e.kids[1].text);
        if (it == vars.end() || it->second.version == kMixedVersion) return {};
        const MatShape& s = it->second;
        if (s.is_row() && !s.cols.count.empty()) return s.cols.count;
        if (s.is_column() && !s.rows.count.empty()) return s.rows.count;
        return "numel(" + e.kids[1].text + "#" + std::to_string(s.version) + ")";
    }
    if (e.kind == MatExpr::kBinary && (e.text == "+" || e.text == "-" || e.text == "*") && e.kids.size() == 2) {
        const std::string a = count_of(e.kids[0]), b = count_of(e.kids[1]);
        if (a.empty() || b.empty() || a.size() + b.size() > 60) return {};
        const double x = std::strtod(a.c_str(), nullptr), y = std::strtod(b.c_str(), nullptr);
        if (std::ranges::all_of(a + b, [](char c) { return c >= '0' && c <= '9'; })) {
            const double v = e.text == "+" ? x + y : e.text == "-" ? x - y : x * y;
            return whole(v) ? count_text(v) : std::string();
        }
        const bool paren = e.text == "*" && (a + b).find_first_of("+-") != std::string::npos;
        return paren ? "(" + a + ")" + e.text + "(" + b + ")" : a + e.text + b;
    }
    return {};
}

MatDim MatShapes::dim(const MatExpr& e, const MatShape& s) const {
    if (s.kind != MatShape::kAny && !s.is_scalar()) return {};
    const std::string n = count_of(e);
    if (n == "1") return {MatDim::kOne, {}};
    if (e.kind == MatExpr::kUnknown) return {};
    return {MatDim::kMany, n};
}

// zeros(n), zeros(r, c), zeros(size(x)): the first `args` of the call's.
MatShape MatShapes::made(const MatExpr& e, size_t args, const std::vector<MatShape>& shapes, bool square) const {
    while (args && e.kids[args].kind == MatExpr::kText) --args;  // ('like', 'single')
    if (!args) return MatShape::scalar();
    MatShape s;
    if (args == 1) {
        const std::string_view f = e.kids[1].callee();
        if (f == "size" && e.kids[1].args() == 1 && e.kids[1].kids[1].kind == MatExpr::kName) {
            const auto it = vars.find(e.kids[1].kids[1].text);
            if (it != vars.end()) s = it->second, s.is.clear(), s.gpu = nullptr;
            return s;
        }
        if (!shapes[0].is_scalar() && shapes[0].kind != MatShape::kAny) return s;
        if (shapes[0].kind == MatShape::kAny && count_of(e.kids[1]).empty()) return s;  // (perhaps a size itself)
        const MatDim d = dim(e.kids[1], shapes[0]);
        if (d.count == "0") return MatShape::empty();
        return square ? MatShape::of(d, d) : MatShape::row(d.count);
    }
    if (args != 2) return s;
    MatDim r = dim(e.kids[1], shapes[0]), c = dim(e.kids[2], shapes[1]);
    if (r.count == "0" || c.count == "0") return MatShape::empty();
    return MatShape::of(std::move(r), std::move(c));
}

// Two sizes side by side in [ ], then the rows one under another.
MatShape MatShapes::joined(const std::vector<std::vector<MatShape>>& rows) const {
    std::optional<MatShape> all;
    const MatGpu* gpu = nullptr;
    bool turned = false;
    const auto sum = [](const MatDim& a, const MatDim& b) {
        const auto of = [](const MatDim& d) { return d.kind == MatDim::kOne ? std::string("1") : d.count; };
        const std::string x = of(a), y = of(b);
        const auto plain = [](const std::string& s) { return !s.empty() && std::ranges::all_of(s, [](char c) { return c >= '0' && c <= '9'; }); };
        MatDim d{MatDim::kMany, {}};
        if (plain(x) && plain(y)) d.count = count_text(std::strtod(x.c_str(), nullptr) + std::strtod(y.c_str(), nullptr));
        return d;
    };
    const auto same = [](const MatDim& a, const MatDim& b) { return a.kind != MatDim::kAny ? a : b; };
    for (const std::vector<MatShape>& r : rows) {
        std::optional<MatShape> line;
        for (const MatShape& s : r) {
            gpu = s.gpu ? s.gpu : gpu, turned |= s.turned;
            if (s.kind == MatShape::kEmpty) continue;
            if (s.kind == MatShape::kAny) return {};
            if (!line) line = s;
            else line = MatShape::of(same(line->rows, s.rows), sum(line->cols, s.cols));
        }
        if (!line) continue;
        if (!all) all = line;
        else all = MatShape::of(sum(all->rows, line->rows), same(all->cols, line->cols));
    }
    if (!all) return MatShape::empty();
    all->gpu = gpu, all->turned = turned, all->here = false, all->is.clear();
    return *all;
}

MatShape MatShapes::together(const MatShape& a, const MatShape& b, const MatExpr* e, std::string_view op, const MatExpr* left, const MatExpr* right) {
    if (e && left && right && ((a.is_row() && b.is_column()) || (a.is_column() && b.is_row()))) {
        const std::string &x = a.is_row() ? a.cols.count : a.rows.count, &y = b.is_row() ? b.cols.count : b.rows.count;
        // A count by a variable's own size (numel(x)) may be another's; 3 and n, or n and m, are told apart on purpose.
        const auto told = [](const std::string& c) { return !c.empty() && c.find('(') == std::string::npos; };
        const bool equal = !x.empty() && x == y, differ = !equal && told(x) && told(y);
        const bool meant = a.here || b.here || (!equal && (a.turned || b.turned));
        if (!differ && !meant) on_expand(*e, op, *left, a, *right, b);
    }
    MatShape s;
    s.gpu = a.gpu ? a.gpu : b.gpu, s.turned = a.turned || b.turned, s.here = a.here || b.here;
    if (a.kind == MatShape::kAny || b.kind == MatShape::kAny) return s;
    if (a.kind == MatShape::kEmpty || b.kind == MatShape::kEmpty) return s.kind = MatShape::kEmpty, s;
    const auto dim = [](const MatDim& x, const MatDim& y) -> MatDim {
        if (x.kind == MatDim::kOne) return y;
        if (y.kind == MatDim::kOne) return x;
        if (x.kind == MatDim::kMany) return {MatDim::kMany, x.count.empty() ? y.count : x.count};
        return y;
    };
    s.kind = MatShape::kSize, s.rows = dim(a.rows, b.rows), s.cols = dim(a.cols, b.cols);
    return s;
}

MatShape MatShapes::index(const MatExpr& e, const MatShape& base, std::string_view name, const std::vector<MatShape>& subs) const {
    MatShape s;
    const std::string tag = name.empty() || base.version == kMixedVersion ? std::string() : std::string(name) + "#" + std::to_string(base.version);
    if (subs.empty()) return base;
    if (std::ranges::all_of(subs, [](const MatShape& x) { return x.is_scalar(); })) s = MatShape::scalar();
    else if (subs.size() == 1) {
        if (e.kids[1].kind == MatExpr::kColon) {
            s = MatShape::column(base.is_row() ? base.cols.count : base.is_column() ? base.rows.count : tag.empty() ? std::string() : "numel(" + tag + ")");
            s.turned = s.here = true;
        } else if (base.is_row()) s = MatShape::row();
        else if (base.is_column()) s = MatShape::column();
        s.turned |= base.turned;
    } else if (subs.size() == 2) {
        const auto along = [&](size_t k, const MatDim& whole) -> MatDim {
            const MatExpr& x = e.kids[k + 1];
            if (x.kind == MatExpr::kColon) {
                if (base.kind == MatShape::kSize && whole.kind != MatDim::kAny) return whole;
                return {base.kind == MatShape::kEmpty ? MatDim::kAny : MatDim::kMany, tag.empty() ? std::string() : "size(" + tag + "," + std::to_string(k + 1) + ")"};
            }
            const MatShape& at = subs[k];
            if (at.is_scalar()) return {MatDim::kOne, {}};
            if (at.is_row() || at.is_column()) return {MatDim::kMany, x.kind == MatExpr::kRange ? at.cols.count : std::string()};  // (a condition's: as many as it holds for)
            return {};
        };
        s = MatShape::of(along(0, base.rows), along(1, base.cols));
    }
    s.gpu = base.gpu;
    return s;
}

MatShape MatShapes::call(const MatExpr& e, std::string_view f, const std::vector<MatShape>& a) {
    const size_t n = a.size();
    MatShape s;
    const auto there = std::ranges::find_if(a, [](const MatShape& x) { return x.gpu != nullptr; });
    const MatGpu* gpu = there == a.end() ? nullptr : there->gpu;
    const auto on = [&](MatShape x) {
        x.gpu = gpu, x.is.clear();
        return x;
    };
    if (n && mat_gpu_to(f)) return s = a[0], s.gpu = mat_gpu_to(f), s;
    if (n && mat_gpu_from(f)) return s = a[0], s.gpu = nullptr, s;
    if (n && one_of(f, kKeeps)) return on(a[0]);
    if (one_of(f, kPairs) && n == 2 && e.kids[2].kind != MatExpr::kText) return together(a[0], a[1], &e, f, &e.kids[1], &e.kids[2]);
    if (one_of(f, kMakes)) {
        s = made(e, n, a, true);
        for (const MatExpr& k : e.kids)
            if (k.kind == MatExpr::kText && mat_gpu_to(k.text)) s.gpu = mat_gpu_to(k.text);
        if (n >= 2 && e.kids[n - 1].is(MatExpr::kText, "like")) s.gpu = a[n - 1].gpu;
        return s;
    }
    if (f == "randi" && n) {
        MatExpr rest = e;  // (without the range it draws from)
        rest.kids.erase(rest.kids.begin() + 1);
        return made(rest, n - 1, {a.begin() + 1, a.end()}, true);
    }
    if (f == "randperm" && n) return MatShape::row(count_of(e.kids[n]));
    if (f == "linspace" || f == "logspace") return n >= 2 ? MatShape::row(n > 2 ? count_of(e.kids[3]) : f == "linspace" ? "100" : "50") : s;
    if (f == "colon" && n == 2) return MatShape::row();
    if (f == "size") return n == 1 ? MatShape::row() : MatShape::scalar();
    if (one_of(f, kScalars)) return MatShape::scalar();
    // Reductions: along the first dimension that is not 1, or the one said.
    const bool sum = one_of(f, kSums), spread = f == "std" || f == "var", most = f == "max" || f == "min";
    if (sum || spread || most) {
        size_t at = sum ? 2 : 3;  // (where the dimension is given)
        if (n >= 1 && n < at) at = 0;
        if (!n) return s;
        if (at && at <= n) {
            if (e.kids[at].is(MatExpr::kText, "all")) return on(MatShape::scalar());
            const std::string d = count_of(e.kids[at]);
            if (d != "1" && d != "2") return on(s);
            const bool known = a[0].kind == MatShape::kSize;
            if (d == "1") return on(MatShape::of({MatDim::kOne, {}}, known ? a[0].cols : MatDim{}));
            return on(MatShape::of(known ? a[0].rows : MatDim{}, {MatDim::kOne, {}}));
        }
        if (a[0].is_row() || a[0].is_column() || a[0].is_scalar()) return on(MatShape::scalar());
        if (a[0].kind == MatShape::kSize && a[0].rows.kind == MatDim::kMany && a[0].cols.kind == MatDim::kMany) return on(MatShape::of({MatDim::kOne, {}}, a[0].cols));
        return on(s);
    }
    if ((f == "find" || f == "unique" || f == "diff" || f == "nonzeros") && n) {
        if (a[0].is_column() || (f == "nonzeros" && a[0].kind == MatShape::kSize)) return on(MatShape::column());
        if (a[0].is_row()) return on(MatShape::row());
        return on(s);
    }
    if ((f == "transpose" || f == "ctranspose") && n == 1) {
        s = a[0];
        std::swap(s.rows, s.cols), s.turned = s.here = true;
        return s;
    }
    if (f == "reshape" && n >= 2) {
        if (n == 3) {
            const auto side = [&](size_t k) { return a[k].kind == MatShape::kEmpty ? MatDim{} : dim(e.kids[k + 1], a[k]); };
            s = MatShape::of(side(1), side(2));
            // (The [] is as many as there are.)
            if (a[1].kind == MatShape::kEmpty && s.cols.kind == MatDim::kOne) s.rows = {MatDim::kMany, a[0].is_row() ? a[0].cols.count : a[0].is_column() ? a[0].rows.count : std::string()};
            if (a[2].kind == MatShape::kEmpty && s.rows.kind == MatDim::kOne) s.cols = {MatDim::kMany, a[0].is_row() ? a[0].cols.count : a[0].is_column() ? a[0].rows.count : std::string()};
        }
        s.turned = s.here = true, s.gpu = gpu;
        return s;
    }
    if (f == "repmat" && n == 3 && a[0].kind == MatShape::kSize) return on(MatShape::of(times(a[0].rows, dim(e.kids[2], a[1])), times(a[0].cols, dim(e.kids[3], a[2]))));
    if (f == "horzcat" && n) return joined({a});
    if (f == "vertcat" && n) {
        std::vector<std::vector<MatShape>> rows;
        for (const MatShape& x : a) rows.push_back({x});
        return joined(rows);
    }
    if (f == "arrayfun" && n >= 2 && std::none_of(e.kids.begin() + 1, e.kids.end(), [](const MatExpr& k) { return k.kind == MatExpr::kText; })) return on(a[1]);
    if (f == "polyval" && n == 2) return on(a[1]);
    if (f == "filter" && n >= 3) return on(a[2]);
    static constexpr std::string_view kThere[] = {"mtimes", "conv", "conv2", "permute", "squeeze", "cat", "repmat"};
    if (one_of(f, kThere)) s.gpu = gpu;
    return s;
}

MatShape MatShapes::of(const MatExpr& e) {
    switch (e.kind) {
        case MatExpr::kNumber: {
            MatShape s = MatShape::scalar();
            s.is = count_of(e);
            return s;
        }
        case MatExpr::kEnd: return MatShape::scalar();
        case MatExpr::kName: {
            const auto it = vars.find(e.text);
            if (it != vars.end()) {
                MatShape s = it->second;
                s.here = false;
                if (s.is_scalar()) s.is = count_of(e);
                return s;
            }
            if (one_of(e.text, kValues)) return MatShape::scalar();
            on_call(e, e.text, {});
            return {};
        }
        case MatExpr::kUnary: {
            MatShape s = e.kids.empty() ? MatShape() : of(e.kids[0]);
            s.is.clear();
            return s;
        }
        case MatExpr::kPostfix: {
            MatShape s = e.kids.empty() ? MatShape() : of(e.kids[0]);
            std::swap(s.rows, s.cols);
            if (!s.is_scalar()) s.turned = s.here = true;
            return s;
        }
        case MatExpr::kRange: {
            for (const MatExpr& k : e.kids) of(k);
            const MatExpr &lo = e.kids[0], &hi = e.kids.back();
            const std::optional<double> a = number(lo), b = number(hi), by = e.kids.size() == 3 ? number(e.kids[1]) : std::optional(1.0);
            if (a && b && by && *by != 0) {
                const double n = std::floor((*b - *a) / *by + 1e-9) + 1;
                if (!(n > 0) || n > 1e15) return MatShape::empty();
                return n == 1 ? MatShape::scalar() : MatShape::row(count_text(n));
            }
            std::string n;
            if (a && by == 1.0 && *a == 1) n = count_of(hi);
            if (a && by == 1.0 && *a == 0) {
                n = count_of(hi);
                if (n.ends_with("-1")) n.resize(n.size() - 2);
                else if (!n.empty()) n += "+1";
            }
            return MatShape::row(n == "1" ? std::string() : n);
        }
        case MatExpr::kBinary: {
            if (e.kids.size() != 2) return {};
            const MatShape a = of(e.kids[0]), b = of(e.kids[1]);
            const std::string& op = e.text;
            if (op == "&&" || op == "||") return MatShape::scalar();
            MatShape s;
            const bool matrix = op == "*" || op == "/" || op == "\\" || op == "^";
            if (!matrix) s = together(a, b, &e, op, &e.kids[0], &e.kids[1]);
            else if (a.is_scalar() || b.is_scalar()) {
                if (op == "*" || (op == "/" && b.is_scalar()) || (op == "\\" && a.is_scalar()) || (a.is_scalar() && b.is_scalar())) s = together(a, b, nullptr, op, nullptr, nullptr);
                else if (op == "^") s = a.is_scalar() ? b : a;
            } else if (op == "*" && a.kind == MatShape::kSize && b.kind == MatShape::kSize) s = MatShape::of(a.rows, b.cols);
            s.gpu = a.gpu ? a.gpu : b.gpu, s.is.clear();
            if (s.is_scalar()) s.is = count_of(e);
            return s;
        }
        case MatExpr::kMatrix: {
            std::vector<std::vector<MatShape>> rows;
            for (const MatExpr& r : e.kids) {
                rows.emplace_back();
                for (const MatExpr& k : r.kids) rows.back().push_back(of(k));
            }
            return joined(rows);
        }
        case MatExpr::kCellArray: {
            for (const MatExpr& r : e.kids)
                for (const MatExpr& k : r.kids) of(k);
            return e.kids.empty() ? MatShape::empty() : MatShape();
        }
        case MatExpr::kField:
            for (const MatExpr& k : e.kids)
                if (k.kind != MatExpr::kName || vars.contains(k.text)) of(k);
            return {};
        case MatExpr::kCall:
        case MatExpr::kCell: {
            const MatExpr& a = e.kids[0];
            std::vector<MatShape> args;
            for (size_t k = 1; k < e.kids.size(); ++k) args.push_back(of(e.kids[k]));
            if (a.kind == MatExpr::kName && !vars.contains(a.text)) {
                on_call(e, a.text, args);
                return e.kind == MatExpr::kCall ? call(e, a.text, args) : MatShape();
            }
            // gpuArray.zeros(...)
            if (a.kind == MatExpr::kField && a.kids[0].kind == MatExpr::kName && mat_gpu_to(a.kids[0].text)) {
                MatShape s = one_of(a.text, kMakes) ? made(e, args.size(), args, true) : a.text == "linspace" ? MatShape::row(args.size() > 2 ? count_of(e.kids[3]) : "100") : MatShape();
                s.gpu = mat_gpu_to(a.kids[0].text);
                return s;
            }
            const MatShape base = of(a);
            on_index(e, base, args);
            if (e.kind == MatExpr::kCell) return {};
            return index(e, base, a.kind == MatExpr::kName ? std::string_view(a.text) : std::string_view(), args);
        }
        default: return {};
    }
}

}  // namespace blit
