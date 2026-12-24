#pragma once
// A result in lower precisions (half, bfloat16, 8-bit floats) against the
// same result in full: what rounding alone would cost it in each format, and
// what was lost by computing in it, in steps of the format, so that an error
// of the arithmetic shows apart from the format's own. The formats are
// numformat.hpp's. Also the script that runs a command once in each format.
#include <string>
#include <string_view>
#include <vector>

#include "arraycmp.hpp"
#include "common.hpp"
#include "numformat.hpp"

namespace blit {

// A format's result: "bf16=out.npy".
struct FormatFile {
    NumFormat format;
    std::string path;
};
// The results typed, and the full array's own type ("dtype=f8"; "" not
// said); false and why. A name with spaces is quoted.
bool format_files_parse(std::string_view text, std::vector<FormatFile>* out, std::string* full_type, std::string* why);

// What became of each value in a format.
struct FormatLoss {
    u64 n = 0;           // the full values that are numbers
    u64 nearest = 0;     // those that came out as the format's nearest number to them
    u64 beyond = 0;      // too large for the format
    u64 lost = 0;        // not 0, and 0 in it
    u64 subnormal = 0;   // below its smallest normal number, with fewer digits
    u64 broken = 0;      // NaN or infinite, where the full one is a number
    u64 foreign = 0;     // no number of the format at all: it was kept, or computed, in a wider one
    double worst_rel = 0;            // the largest |error| / |full|
    double worst = 0, mean = 0;      // |error| in the format's steps at the full value
    u64 at = 0;                      // where the worst is
    double snr = 0;                  // the signal over the error, in dB (infinite: no error)
    double scale = 1;                // the values were multiplied by it first
    std::vector<u64> worst_at;       // the ten worst, the worst first
};
// Every value rounded to the format, to nearest, and held at its largest number.
FormatLoss format_rounded(const std::vector<double>& full, const NumFormat& f, double scale = 1);
// What was computed in it.
FormatLoss format_computed(const std::vector<double>& full, const std::vector<double>& got, const NumFormat& f);
// The power of two that brings the largest value just within the format.
double format_scale(const std::vector<double>& full, const NumFormat& f);

struct FormatResult {
    NumFormat format;
    std::string name;  // its file's
    NumArray got;
};
// The page: every format's rounding, then each result computed.
std::string formats_markdown(const std::string& name, const NumArray& full, const std::vector<FormatResult>& results);

// How a raw result of so many bytes is read, for n values: in its format, or
// in the f32 or f64 the program kept it in, as its size says.
std::string format_file_type(u64 bytes, u64 n, const NumFormat& f);

// ---- a command run in each format

struct FormatRunAsk {
    std::string command, result;  // {format} in either is the format's name
    struct One {
        NumFormat format;
        std::string as;           // what the command calls it
    };
    std::vector<One> formats;     // the full one first
};
// "f32 f16 bf16=bfloat16 e4m3"; false and why.
bool format_run_parse(const std::string& command, const std::string& result, std::string_view formats, FormatRunAsk* out, std::string* why);
// The script, run in the project's folder. Each run's result is moved to a
// folder of blit's, and a file that was there before is put back.
std::string format_run_script(const FormatRunAsk& ask);
// What it said, a line at a time.
struct FormatRunSaid {
    std::string running;               // the format's name, as a run begins
    std::vector<FormatFile> files;     // the results so far, in order
    std::string failed;                // why it stopped
    void line(std::string_view l, const FormatRunAsk& ask);

private:
    std::string last_;  // (the last line a command printed)
};

}  // namespace blit
