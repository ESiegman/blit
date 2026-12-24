#pragma once
// Charts, drawn as the Markdown preview's diagrams are (diagram.hpp: a
// drawing in points, painted by blit's own rasterizer, text in the
// editor's font): series of points as lines, steps, areas, markers or
// bars over axes with even ticks, linear or logarithmic; lines across the
// plot from one point to another (a roofline's ceilings), each named; a
// legend; the title. What it is laid out with is kept (ChartFrame): where
// the plot is and how its numbers map to it, and where each marker went,
// so that what is under the pointer, or a row's point, is found without
// drawing it again.
#include <cmath>
#include <limits>
#include <string>
#include <utility>
#include <vector>

#include "common.hpp"
#include "diagram.hpp"
#include "numbuf.hpp"

namespace blit {

constexpr u8 kChartNextInk = 0xff;  // (a series' colour: the next of the palette's for series)

// A series' numbers along one axis: its own, a buffer's as they are kept
// (NumSpan: not copied), or evenly spaced ones worked out as they are read.
class ChartValues {
public:
    ChartValues() = default;
    ChartValues(std::vector<double> v) : own_(std::move(v)) {}
    ChartValues(NumSpan s) : kind_(kSpan), span_(std::move(s)) {}
    static ChartValues even(double start, double step, size_t n) {
        ChartValues v;
        v.kind_ = kEven, v.start_ = start, v.step_ = step, v.n_ = n;
        return v;
    }
    size_t size() const { return kind_ == kOwn ? own_.size() : kind_ == kSpan ? span_.size() : n_; }
    bool empty() const { return size() == 0; }
    double operator[](size_t i) const { return kind_ == kOwn ? own_[i] : kind_ == kSpan ? span_.number(i) : start_ + step_ * static_cast<double>(i); }
    bool shared() const { return kind_ == kSpan; }
    void push_back(double v) { own_.push_back(v); }  // (its own numbers only)
    void reserve(size_t n) { own_.reserve(n); }

private:
    enum Kind : u8 { kOwn, kSpan, kEven } kind_ = kOwn;
    std::vector<double> own_;
    NumSpan span_;
    double start_ = 0, step_ = 1;
    size_t n_ = 0;
};

struct ChartSeries {
    enum Kind : u8 { kLine, kStep, kArea, kMarkers, kBars };
    std::string name;
    Kind kind = kLine;
    ChartValues x, y;  // (points that are not numbers, or not above 0 on a log axis, are left out)
    u8 ink = kChartNextInk;
};

struct ChartAxis {
    std::string title;
    bool log = false;
    double lo = std::numeric_limits<double>::quiet_NaN(), hi = std::numeric_limits<double>::quiet_NaN();  // (NaN: from the data)
    std::vector<std::string> names;  // categories: 0, 1, ... named (the x axis of bars)
};

// A line across the plot from (x0, y0) to (x1, y1), in the data's numbers,
// cut to the plot; its name written over it, `label_at` of the way along
// what is on show (1: at its right end, 0: its left).
struct ChartRule {
    double x0 = 0, y0 = 0, x1 = 0, y1 = 0;
    std::string name;
    u8 ink = kMdMuted;
    bool dashed = false;
    float label_at = 1;
};

struct Chart {
    std::string title;
    ChartAxis x, y;
    std::vector<ChartSeries> series;
    std::vector<ChartRule> rules;
};

// How a chart was laid out: the plot's box (points) and the numbers at its
// edges; each marker's or bar's middle, by series and point.
struct ChartFrame {
    float px = 0, py = 0, pw = 0, ph = 0;
    double x0 = 0, x1 = 1, y0 = 0, y1 = 1;
    bool xlog = false, ylog = false;
    struct Mark {
        u32 series = 0, point = 0;
        float x = 0, y = 0;
    };
    std::vector<Mark> marks;  // (a series of many points: those drawn)
    float to_x(double v) const;
    float to_y(double v) const;
    double from_x(float p) const;
    double from_y(float p) const;
    bool inside(float x, float y) const { return x >= px && x <= px + pw && y >= py && y <= py + ph; }
    // The mark nearest (x, y), within `reach` points: its index in marks, or -1.
    i64 nearest(float x, float y, float reach) const;
};

// Even ticks between lo and hi, about `most` of them at most (1, 2 or 5
// times a power of ten apart; on a log axis, powers of ten, or every few
// of them), and how each is written.
std::vector<double> chart_ticks(double lo, double hi, bool log, int most, std::vector<std::string>* labels = nullptr);
// A number as an axis or the pointer writes it: short (1.5k, 2.1M, 3e-6).
std::string chart_number(double v);

// The chart laid out in w by h points. False with *err when there is
// nothing to draw (no series with a number in it).
bool chart_layout(const Chart& c, const DiagramStyle& style, float w, float h, Drawing* out, ChartFrame* frame, std::string* err);

// What a chart is painted in: its font, inks, and pixels to a point.
struct ChartLooks {
    float density = 1, size = 13;
    std::string font_path;
    int font_index = 0;
    DiagramPalette pal;
};
// The chart laid out and painted, w by h pixels (rgba). False with *err when
// there is nothing to draw, or with none when it was told to stop. For any
// thread.
bool chart_picture(const Chart& c, const ChartLooks& looks, int w, int h, std::stop_token stop, ChartFrame* frame, std::vector<u8>* rgba, std::string* err);

}  // namespace blit
