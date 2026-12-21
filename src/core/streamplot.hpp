#pragma once
// The numbers in a device's lines, plotted (M18): a serial port's, an RTT
// channel's. A line of them is one the Arduino IDE's serial plotter draws
// (numbers apart by spaces, tabs or commas, each alone or after a label
// and ':' or '='), or Teleplot's (">name:value", ">name:time:value", what
// follows a '|' or a unit's '§' left out). Each name is a real variable
// of a VCD that grows as the lines come, its time the host's when each
// came (microseconds from the first), which a wave tab follows: its rows
// drawn as plots on its analog lanes (waveview.hpp's WaveFormat::analog).
// A name first seen once the file has its header has the file written
// again whole, the new one in its header (a file put in the place of the
// last: the tab reads it again); after that, each line's numbers are
// added to its end.
//
// Threads: the stream's reader tells it lines (line); the main thread asks
// for its CSV, its names. Each takes its mutex.
#include <atomic>
#include <cstdio>
#include <mutex>
#include <string>
#include <string_view>
#include <utility>
#include <vector>

#include "common.hpp"

namespace blit {

// A line's numbers, each with its name ("value1", "value2", ... where it
// has none: its place in the line); false if the line is not one of
// numbers. Its escapes (a colour's) are left out first.
bool plot_parse(std::string_view line, std::vector<std::pair<std::string, double>>* out);

class StreamPlot {
public:
    // Written to `path` (made empty now: a tab opened on it waits for its
    // header); its variables in a scope named `scope`. Its time 0 the first
    // line's, or `origin_ns` (Unix ns) where that is given: then its header
    // says so (a $comment's unix_ns=), and its tab is on the time bus with
    // its clock known (bpftrace's plots).
    StreamPlot(std::string path, std::string scope, u64 origin_ns = 0);
    ~StreamPlot();
    StreamPlot(const StreamPlot&) = delete;
    StreamPlot& operator=(const StreamPlot&) = delete;

    // ---- the reader's thread
    void line(std::string_view text, u64 wall_ns);
    // Numbers already had (the live watch's scope), named.
    void values(const std::vector<std::pair<std::string, double>>& vals, u64 wall_ns);
    // Every row dropped and the file written again empty of them (a
    // scope's next capture in place of the last); the names kept.
    void restart();

    // ---- any thread
    const std::string& path() const { return path_; }
    std::vector<std::string> names() const;
    u64 lines() const;  // (lines of numbers taken)
    std::string error() const;  // (why the file could not be written: "" none)
    // Every line's numbers kept, as CSV: the seconds from the first, then a
    // column a name (empty where the line had none of it).
    std::string csv() const;
    // Whether the file has been written to since this was last asked (the
    // main thread: the wave tab following it told).
    bool take_written() { return written_.exchange(false, std::memory_order_acq_rel); }

    static constexpr size_t kKept = 1'000'000;  // lines kept for the CSV and for a file written again (past it: dropped from the start)

private:
    struct Row {
        u64 us = 0;
        std::vector<std::pair<u32, double>> vals;
    };
    // (With the mutex held.)
    bool write_whole();
    void write_row(const Row& r);
    std::string id_of(u32 var) const;

    std::string path_, scope_;
    mutable std::mutex mu_;
    std::vector<std::string> names_;
    std::vector<Row> rows_;
    size_t dropped_ = 0;
    u64 t0_ = 0, last_us_ = ~0ull, lines_ = 0, origin_ = 0;
    bool started_ = false;
    std::FILE* out_ = nullptr;
    std::string error_;
    std::atomic<bool> written_{false};
    std::vector<std::pair<std::string, double>> parsed_;  // (scratch)
};

}  // namespace blit
