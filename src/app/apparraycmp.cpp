// "Compare two arrays…" (arraycmp.hpp): a result against a reference, with
// a tolerance; the report in the Docs tab, and where they differ as a
// picture (|A - B| as a .npy, opened in the inspector) for one of two
// dimensions or more.
#include "apparraycmp.hpp"
#include "strutil.hpp"
#include "arraycmp.hpp"
#include "fsio.hpp"

namespace blit {

namespace {
std::string file_name(std::string_view path) { return std::string(path_base(path)); }

// What comparing two files came to: why it could not be done, else the
// report, how many differ, and the difference as a picture (its .npy; "":
// none).
struct Compared {
    std::string why, report, picture;
    u64 differ = 0, n = 0;
};

Compared compare(const std::string& pa, const std::string& pb, const ArrayTolerance& tol, const std::string& dtype, std::stop_token stop) {
    Compared out;
    auto read = [&](const std::string& path, NumArray* into) {
        std::string text, why;
        if (!fs_read_whole(path, &text, &why, 1ull << 31, stop)) return out.why = "Cannot read " + path, false;
        if (!array_read(path, text, dtype, into, &why)) return out.why = file_name(path) + ": " + why, false;
        return !stop.stop_requested();
    };
    NumArray a, b;
    if (!read(pa, &a) || !read(pb, &b)) return out;
    ArrayDiff d;
    if (!array_compare(a, b, tol, &d, &out.why)) return out;
    out.differ = d.differ, out.n = d.n;
    out.report = array_compare_markdown(file_name(pa), a, file_name(pb), b, tol, d);
    if (d.differ && a.shape.size() >= 2 && !stop.stop_requested()) {
        const std::string dir = cache_dir() + "/compare";
        out.picture = dir + "/" + file_name(pa) + "-against-" + file_name(pb) + ".npy";
        std::string err;
        if (fs_mkdirs(dir, &err) && fs_write(out.picture, npy_f32(a.shape, d.diff), &err)) out.report += "|A - B| as a picture: `" + out.picture + "`\n";
        else out.picture.clear();
    }
    return out;
}
}  // namespace

void ArrayCmpFeature::compare_ask() {
    const std::string start = workspace_.build_root();
    status_.ask_file("The array to check, A (.npy, .csv, .txt, raw .f32/.f64/.bin)", start.empty() ? std::string() : start + "/", [this](const std::string& a) {
        if (a.empty()) return;
        const std::string pa = full_path(a);
        status_.ask_file("The reference, B", pa.substr(0, pa.find_last_of('/') + 1), [this, pa](const std::string& b) {
            if (b.empty()) return;
            const std::string pb = full_path(b);
            status_.ask("Tolerance (rtol=1e-5 atol=1e-8, or ulp=4; a raw file's type: dtype=f8)", tol_, [this, pa, pb](const std::string& t) {
                tol_ = t;
                compare_run(pa, pb, t);
            });
        });
    });
}

void ArrayCmpFeature::compare_run(const std::string& pa, const std::string& pb, const std::string& tol_text) {
    // (dtype=... taken out for the raw files; the rest is the tolerance.)
    std::string rest, dtype;
    for (size_t at = 0; at < tol_text.size();) {
        const size_t end = std::min(tol_text.find(' ', at), tol_text.size());
        const std::string w = tol_text.substr(at, end - at);
        at = end + 1;
        if (w.starts_with("dtype=")) dtype = w.substr(6);
        else if (!w.empty()) rest += w + " ";
    }
    ArrayTolerance tol;
    std::string why;
    if (!read_tolerance(rest, &tol, &why)) return status_.notify(why, 1);
    // (Read and compared on a worker: arrays may be gigabytes.)
    const std::string comparing = "Comparing " + file_name(pa) + " with " + file_name(pb) + "\xE2\x80\xA6";
    status_.notify(comparing);
    tasks_.job([this, pa, pb, tol, dtype, comparing](std::stop_token stop) -> std::function<void()> {
        Compared c = compare(pa, pb, tol, dtype, stop);
        if (stop.stop_requested()) return {};
        return [this, pa, comparing, c = std::move(c)] {
            status_.unnotify(comparing);
            if (!c.why.empty()) return status_.notify(c.why, 1);
            panels_.open_page("Compare: " + file_name(pa), c.report);
            status_.notify(c.differ ? std::to_string(c.differ) + " of " + std::to_string(c.n) + " values differ" : "All " + std::to_string(c.n) + " values agree", c.differ ? 1 : 0);
            if (!c.picture.empty()) docs_.open_file(c.picture.c_str());
        };
    });
}

}  // namespace blit
