// The squarified treemap (squarify.hpp).
#include "squarify.hpp"

#include <algorithm>

namespace blit {

std::vector<SquareBox> squarify(std::span<const double> sizes, float x, float y, float w, float h) {
    std::vector<SquareBox> out;
    std::vector<std::pair<size_t, double>> v;
    double total = 0;
    for (size_t k = 0; k < sizes.size(); ++k)
        if (sizes[k] > 0) v.push_back({k, sizes[k]}), total += sizes[k];
    if (v.empty() || w < 1 || h < 1) return out;
    std::ranges::stable_sort(v, [](const auto& a, const auto& b) { return a.second > b.second; });
    const double scale = static_cast<double>(w) * h / total;
    for (auto& e : v) e.second *= scale;
    // (A row's worst aspect, were it these items' along a side this long.)
    auto worst = [](double sum, double mx, double mn, double side) {
        const double s2 = sum * sum, side2 = side * side;
        return std::max(side2 * mx / s2, s2 / (side2 * mn));
    };
    size_t i = 0;
    double rx = x, ry = y, rw = w, rh = h;
    while (i < v.size()) {
        const double side = std::min(rw, rh);
        size_t j = i;
        double sum = 0, mx = 0, mn = 1e300, best = 1e300;
        while (j < v.size()) {
            const double a = v[j].second;
            const double w2 = worst(sum + a, std::max(mx, a), std::min(mn, a), side);
            if (j > i && w2 > best) break;
            best = w2, sum += a, mx = std::max(mx, a), mn = std::min(mn, a);
            ++j;
        }
        const double thick = side > 0 ? sum / side : 0;
        double along = 0;
        for (size_t k = i; k < j; ++k) {
            const double len = thick > 0 ? v[k].second / thick : 0;
            SquareBox b;
            b.item = v[k].first;
            if (rw >= rh) b.x = static_cast<float>(rx), b.y = static_cast<float>(ry + along), b.w = static_cast<float>(thick), b.h = static_cast<float>(len);
            else b.x = static_cast<float>(rx + along), b.y = static_cast<float>(ry), b.w = static_cast<float>(len), b.h = static_cast<float>(thick);
            along += len;
            out.push_back(b);
        }
        if (rw >= rh) rx += thick, rw -= thick;
        else ry += thick, rh -= thick;
        i = j;
    }
    return out;
}

void squarify_nested(const SquareNest& nest, u32 node, float x, float y, float w, float h, int level) {
    for (const SquareBox& b : squarify(nest.sizes(node, level), x, y, w, h)) {
        const u32 in = nest.take(node, b, level);
        if (in != SquareNest::kLeaf && level < nest.depth && b.w > 2 * nest.pad + nest.least_w && b.h > nest.top + nest.pad + nest.least_h)
            squarify_nested(nest, in, b.x + nest.pad, b.y + nest.top, b.w - 2 * nest.pad, b.h - nest.top - nest.pad, level + 1);
    }
}

}  // namespace blit
