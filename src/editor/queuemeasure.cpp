// What every kind of run is measured by (queuemeasure.hpp).
#include "queuemeasure.hpp"

#include <algorithm>
#include <cctype>

#include "strutil.hpp"

namespace blit {

bool queue_named(std::string_view found, std::string_view name) {
    if (name.empty() || found.size() < name.size()) return false;
    if (str_lower(found.substr(0, name.size())) != str_lower(name)) return false;
    if (found.size() == name.size()) return true;
    const unsigned char next = static_cast<unsigned char>(found[name.size()]);
    return !std::isalnum(next) && next != '_' && next < 0x80;
}

void queue_stays(const std::vector<double>& came, const std::vector<double>& left, double from, double to, QueueMeasuredNode* n) {
    if (to <= from || left.empty()) return;
    // How many were there before: as many as leave with none come to be them.
    size_t c = 0;
    i64 inside = 0, least = 0;
    for (const double t : left) {
        while (c < came.size() && came[c] <= t) ++c, ++inside;
        least = std::min(least, --inside);
    }
    const size_t before = static_cast<size_t>(-least);
    double area = static_cast<double>(before) * (to - from);
    for (const double t : came) area += to - t;
    for (const double t : left) area -= to - t;
    n->inside = area / (to - from);
    // The first to come is the first to leave: each that came with when it left.
    std::vector<double> stays;
    for (size_t k = before; k < left.size() && k - before < came.size(); ++k) stays.push_back(left[k] - came[k - before]);
    if (stays.empty()) return;
    double sum = 0;
    for (const double s : stays) sum += s;
    n->stay = sum / static_cast<double>(stays.size());
    std::ranges::sort(stays);
    auto part = [&](double p) { return stays[static_cast<size_t>(p * static_cast<double>(stays.size() - 1))]; };
    n->p50 = part(0.5), n->p99 = part(0.99);
}

}  // namespace blit
