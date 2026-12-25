#include "plotfiles.hpp"

#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <utility>

namespace blit {

bool plot_limits_drawn(const PlotAxes& a, const double (&lim)[4]) {
    auto drawn = [](double lo, double hi, bool log) { return std::isfinite(lo) && std::isfinite(hi) && std::isfinite(hi - lo) && lo != hi && (!log || (lo > 0 && hi > 0)); };
    return drawn(lim[0], lim[1], a.log_x) && drawn(lim[2], lim[3], a.log_y);
}

std::vector<PlotAxes> plot_axes_read(std::string_view text) {
    std::vector<PlotAxes> out;
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string line(text.substr(at, nl - at));
        at = nl + 1;
        PlotAxes a;
        char xs[16] = {}, ys[16] = {};
        if (std::sscanf(line.c_str(), "%d %lf %lf %lf %lf %lf %lf %lf %lf %15s %15s", &a.index, &a.box[0], &a.box[1], &a.box[2], &a.box[3], &a.lim[0], &a.lim[1], &a.lim[2],
                        &a.lim[3], xs, ys) != 11)
            continue;
        const std::string x = xs, y = ys;
        a.log_x = x == "log", a.log_y = y == "log";
        a.pans = (x == "linear" || a.log_x) && (y == "linear" || a.log_y);
        out.push_back(a);
    }
    return out;
}

std::vector<PlotSeries> plot_series_read(std::string_view text) {
    std::vector<PlotSeries> out;
    auto numbers = [](std::string_view v) {
        std::vector<double> got;
        for (size_t at = 0; at < v.size();) {
            size_t comma = v.find(',', at);
            if (comma == std::string_view::npos) comma = v.size();
            if (comma > at) got.push_back(std::strtod(std::string(v.substr(at, comma - at)).c_str(), nullptr));
            at = comma + 1;
        }
        return got;
    };
    for (size_t at = 0; at < text.size();) {
        size_t nl = text.find('\n', at);
        if (nl == std::string_view::npos) nl = text.size();
        const std::string_view line(text.data() + at, nl - at);
        at = nl + 1;
        const size_t t1 = line.find('\t'), t2 = t1 == std::string_view::npos ? t1 : line.find('\t', t1 + 1), t3 = t2 == std::string_view::npos ? t2 : line.find('\t', t2 + 1);
        if (t3 == std::string_view::npos) continue;
        PlotSeries s;
        s.axes = std::atoi(std::string(line.substr(0, t1)).c_str());
        s.name = std::string(line.substr(t1 + 1, t2 - t1 - 1));
        s.x = numbers(line.substr(t2 + 1, t3 - t2 - 1));
        s.y = numbers(line.substr(t3 + 1));
        if (s.x.size() == s.y.size() && !s.x.empty()) out.push_back(std::move(s));
    }
    return out;
}

}  // namespace blit
