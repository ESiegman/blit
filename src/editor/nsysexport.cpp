// Nsight Systems' reports turned into the SQLite files tracensys.cpp reads
// (nsysexport.hpp). The report's own format is nsys's alone, so nsys does
// it, on the machine that has the file, once: into blit's cache, which only
// the user can read (a report holds the environment its program ran in).
#include "nsysexport.hpp"

#include <algorithm>
#include <cstdlib>
#include <memory>

#include <sys/stat.h>

#include "datafile.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "sql.hpp"

namespace blit {

namespace {

constexpr u32 kExportMs = 30 * 60'000;  // (a report of gigabytes takes nsys minutes)
constexpr size_t kRanksMost = 512;
constexpr size_t kStrangers = 4;  // files of other runs met before the rest are left alone

// A name with each of its numbers as one '#'.
std::string unnumbered(std::string_view name) {
    std::string out;
    for (const char c : name) {
        const bool digit = c >= '0' && c <= '9';
        if (!digit) out += c;
        else if (out.empty() || out.back() != '#') out += '#';
    }
    return out;
}

// Names in the order of the numbers in them (rank2 before rank10).
bool before(std::string_view a, std::string_view b) {
    size_t i = 0, k = 0;
    auto digit = [](char c) { return c >= '0' && c <= '9'; };
    while (i < a.size() && k < b.size()) {
        if (digit(a[i]) && digit(b[k])) {
            while (i < a.size() && a[i] == '0') ++i;
            while (k < b.size() && b[k] == '0') ++k;
            size_t m = i, n = k;
            while (m < a.size() && digit(a[m])) ++m;
            while (n < b.size() && digit(b[n])) ++n;
            if (m - i != n - k) return m - i < n - k;
            if (const int c = a.substr(i, m - i).compare(b.substr(k, n - k))) return c < 0;
            i = m, k = n;
        } else {
            if (a[i] != b[k]) return a[i] < b[k];
            ++i, ++k;
        }
    }
    return a.size() - i < b.size() - k;
}

// When a file was last written (0: not known); compared with others' of its machine only.
i64 stamp_of(const std::string& path) {
    if (is_remote(path)) return fs_remote_stamp(path);
    struct stat st{};
    return ::stat(path.c_str(), &st) == 0 ? static_cast<i64>(st.st_mtime) : 0;
}

// A path's number (FNV-1a), the same from one start of blit to the next.
u64 number_of(std::string_view text) {
    u64 h = 0xcbf29ce484222325;
    for (const char c : text) h = (h ^ static_cast<u8>(c)) * 0x100000001b3;
    return h;
}

std::string stem_of(const std::string& path) { return path.substr(0, path.find_last_of('.')); }

// The SQLite file of a report: the one beside it if it is no older, else
// one that nsys makes now ("" with *why).
std::string exported(const std::string& path, std::stop_token stop, std::string* why) {
    if (is_remote(path)) {  // (its machine may be being connected to yet)
        std::string at;
        std::shared_ptr<Remote> r;
        for (int waited = 0; !r && waited < 30000 && !stop.stop_requested(); waited += 200) r = remote_for(path, &at, 200);
        if (!r) return *why = remote_error(path), "";
    }
    const std::string beside = stem_of(path) + ".sqlite";
    const i64 made = stamp_of(path);
    if (!made) return *why = "there is no such file", "";
    if (fs_kind(beside) == 1 && stamp_of(beside) >= made) return beside;
    std::string host, there = path;
    if (is_remote(path)) split_remote(path, &host, &there);
    const std::string prefix = path.substr(0, path.size() - there.size());
    // (Named for the file it is of and when that was written: made once.)
    char name[64];
    std::snprintf(name, sizeof name, "%016llx-%llx.sqlite", static_cast<unsigned long long>(number_of(there)), static_cast<unsigned long long>(made));
    std::string folder;
    if (host.empty()) {
        folder = cache_dir();
        if (folder.empty()) return *why = "blit has no cache folder for the export", "";
        folder += "/nsys";
    }
    std::string said, err;
    int code = 0;
    if (!engine_capture(host, {"sh", "-c", nsys_export_script(), "nsys-export", there, name, folder}, {}, kExportMs, stop, &said, &err, &code, why)) {
        if (!why->empty()) *why = "nsys could not export it: " + *why;
        return {};
    }
    if (code == 127) {
        *why = "a .nsys-rep is in a format only nsys reads, and " + not_installed("nsys", host) + ". Export it where nsys is (nsys export --type sqlite " + there.substr(there.find_last_of('/') + 1) + "), and open the .sqlite";
        return {};
    }
    while (!said.empty() && said.back() == '\n') said.pop_back();
    said.erase(0, said.find_last_of('\n') + 1);  // (its last line)
    if (code || said.empty()) {
        while (!err.empty() && err.back() == '\n') err.pop_back();
        *why = "nsys could not export it" + (err.empty() ? " (exit status " + std::to_string(code) + ")" : ": " + err.substr(err.find_last_of('\n') + 1));
        return {};
    }
    return prefix + said;
}

}  // namespace

bool is_nsys_path(std::string_view path) { return path.ends_with(".nsys-rep") || path.ends_with(".qdrep"); }

std::vector<std::string> nsys_rank_names(const std::vector<std::string>& names, const std::string& name) {
    const std::string like = unnumbered(name);
    if (like.starts_with("report#.") || like.find('#') == std::string::npos) return {name};
    std::vector<std::string> out;
    for (const std::string& n : names)
        if (n != name && unnumbered(n) == like) out.push_back(n);
    out.push_back(name);
    std::ranges::sort(out, before);
    return out;
}

const char* nsys_export_script() {
    return R"SH(umask 077
file=$1 name=$2 dir=${3:-${XDG_CACHE_HOME:-$HOME/.cache}/blit/nsys}
out=$dir/$name
if [ -s "$out" ]; then touch "$out"; printf '%s\n' "$out"; exit 0; fi
nsys=
for p in "$(command -v nsys)" /usr/local/cuda/bin/nsys /opt/nvidia/nsight-systems/*/bin/nsys /opt/nvidia/nsight-systems-cli/*/bin/nsys; do
    if [ -n "$p" ] && [ -x "$p" ]; then nsys=$p; break; fi
done
[ -n "$nsys" ] || exit 127
mkdir -p "$dir" || exit 1
# Exports not opened for two weeks go.
find "$dir" -name '*.sqlite' -mtime +14 -exec rm -f {} +
part=$dir/part-$$-$name
trap 'rm -f "$part"' EXIT
"$nsys" export --type sqlite --force-overwrite true --output "$part" "$file" >&2 || exit 1
[ -s "$part" ] || { echo "it wrote nothing" >&2; exit 1; }
mv -f "$part" "$out" && printf '%s\n' "$out"
)SH";
}

bool read_nsys_files(const std::string& path, std::stop_token stop, TraceIndex* out, TraceAbout* about, std::string* why) {
    const size_t slash = path.find_last_of('/') + 1;
    const std::string folder = path.substr(0, slash), name = path.substr(slash);
    struct Open {
        std::string name;
        std::unique_ptr<SqlDb> db;
        NsysSession session;
    };
    auto open = [&](const std::string& of, Open* into, std::string* bad) {
        const std::string file = is_nsys_path(of) ? exported(folder + of, stop, bad) : folder + of;
        if (file.empty()) return false;
        into->name = of;
        into->db = open_trace_db(file, stop, bad);
        if (!into->db) return false;
        if (!looks_like_nsys(*into->db, stop)) return *bad = "not an Nsight Systems export", false;
        into->session = nsys_session(*into->db, stop);
        return true;
    };
    Open first;
    if (!open(name, &first, why)) return false;

    // The run's other ranks: those whose recording was going on at the same time.
    std::vector<Open> files;
    std::vector<std::string> names;
    if (first.session.start)
        for (const FsEntry& e : fs_list(folder.size() > 1 ? folder.substr(0, folder.size() - 1) : folder))
            if (!e.dir) names.push_back(e.name);
    // (Those nearest by number are asked first: where they are of other runs, so are the rest.)
    std::vector<std::string> others = nsys_rank_names(names, name);
    const auto me = std::ranges::find(others, name) - others.begin();
    std::vector<std::pair<long, std::string>> near;
    for (size_t i = 0; i < others.size(); ++i)
        if (static_cast<long>(i) != me) near.emplace_back(std::labs(static_cast<long>(i) - me), others[i]);
    std::ranges::stable_sort(near, {}, &std::pair<long, std::string>::first);
    size_t strangers = 0;
    const u64 from = first.session.start, to = from + first.session.length;
    files.push_back(std::move(first));
    std::string missed;
    for (const auto& [far, n] : near) {
        if (stop.stop_requested()) return false;
        if (files.size() == 1 && strangers >= kStrangers) break;
        if (files.size() >= kRanksMost) {
            missed += (missed.empty() ? "" : "; ") + ("only " + std::to_string(kRanksMost) + " ranks are shown");
            break;
        }
        Open o;
        std::string bad;
        if (!open(n, &o, &bad)) {
            missed += (missed.empty() ? "" : "; ") + n + ": " + bad;
            continue;
        }
        const u64 a = o.session.start, b = a + o.session.length;
        if (!a || a > to || b < from) ++strangers;
        else files.push_back(std::move(o));
    }
    std::ranges::sort(files, [](const Open& a, const Open& b) { return before(a.name, b.name); });
    std::vector<std::pair<std::string, SqlDb*>> dbs;
    for (const Open& o : files) dbs.emplace_back(o.name, o.db.get());
    about->broken = missed;
    return read_nsys_trace(dbs, stop, out, about, why);
}

}  // namespace blit
