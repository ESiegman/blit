// "Compare two arrays…" (arraycmp.hpp): a result against a reference, with
// a tolerance; the report in the Docs tab, and where they differ as a
// picture (|A - B| as a .npy, opened in the inspector) for one of two
// dimensions or more.
#include "app.hpp"
#include "arraycmp.hpp"
#include "fsio.hpp"

namespace blit {

namespace {
std::string file_name(std::string_view path) { return std::string(path.substr(path.find_last_of('/') + 1)); }
}  // namespace

void App::array_compare_ask() {
    const std::string start = build_root();
    find_choose(kFindOpen, "The array to check, A (.npy, .csv, .txt, raw .f32/.f64/.bin)", start.empty() ? std::string() : start + "/", [this](const std::string& a) {
        if (a.empty()) return;
        const std::string pa = full_path(a);
        find_choose(kFindOpen, "The reference, B", pa.substr(0, pa.find_last_of('/') + 1), [this, pa](const std::string& b) {
            if (b.empty()) return;
            const std::string pb = full_path(b);
            find_choose(kFindInput, "Tolerance (rtol=1e-5 atol=1e-8, or ulp=4; a raw file's type: dtype=f8)", array_tol_, [this, pa, pb](const std::string& t) {
                array_tol_ = t;
                array_compare_run(pa, pb, t);
            });
        });
    });
}

void App::array_compare_run(const std::string& pa, const std::string& pb, const std::string& tol_text) {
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
    if (!read_tolerance(rest, &tol, &why)) return notify(why, 1);
    NumArray a, b;
    std::string ta, tb;
    if (!fs_read(pa, &ta, 1ull << 31)) return notify("Cannot read " + pa, 1);
    if (!fs_read(pb, &tb, 1ull << 31)) return notify("Cannot read " + pb, 1);
    if (!array_read(pa, ta, dtype, &a, &why)) return notify(file_name(pa) + ": " + why, 1);
    if (!array_read(pb, tb, dtype, &b, &why)) return notify(file_name(pb) + ": " + why, 1);
    ArrayDiff d;
    if (!array_compare(a, b, tol, &d, &why)) return notify(why, 1);
    std::string md = array_compare_markdown(file_name(pa), a, file_name(pb), b, tol, d);
    std::string picture;
    if (d.differ && a.shape.size() >= 2) {
        const std::string dir = cache_dir() + "/compare";
        picture = dir + "/" + file_name(pa) + "-against-" + file_name(pb) + ".npy";
        std::string err;
        if (fs_mkdirs(dir, &err) && fs_write(picture, npy_f32(a.shape, d.diff), &err)) md += "|A - B| as a picture: `" + picture + "`\n";
        else picture.clear();
    }
    docs_open("Compare: " + file_name(pa), md);
    notify(d.differ ? std::to_string(d.differ) + " of " + std::to_string(d.n) + " values differ" : "All " + std::to_string(d.n) + " values agree", d.differ ? 1 : 0);
    if (!picture.empty()) open_path(picture.c_str());
}

}  // namespace blit
