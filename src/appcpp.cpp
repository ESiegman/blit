// C and C++ depth (milestone 23): the tools' results read on workers and
// put to use on the main thread. Clang's optimisation remarks as problems
// (what it did not do) and as a table of every remark by pass; coverage
// from a file (lcov, gcov's JSON or text, coverage.py's JSON).
#include <algorithm>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "fsio.hpp"
#include "remarks.hpp"
#include "tests.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

struct App::CppWork {
    std::mutex mu;
    std::vector<std::function<void(App&)>> done;  // (mu) what the jobs finished leave for the main thread
    size_t running = 0;                           // (the main thread's) jobs started and not yet taken
    std::vector<std::jthread> threads;            // (last: they end before what they write to goes)
};

// A job on a worker; what it gives back is run on the main thread.
void App::cpp_job(std::function<std::function<void(App&)>(std::stop_token)> job) {
    if (!cpp_) cpp_ = std::make_shared<CppWork>();
    CppWork* w = cpp_.get();
    ++w->running;
    w->threads.emplace_back([w, job = std::move(job)](std::stop_token stop) {
        std::function<void(App&)> then = job(stop);
        {
            std::lock_guard lock(w->mu);
            w->done.push_back(then ? std::move(then) : [](App&) {});
        }
        post_wake(Wake::kCpp);
    });
}

void App::cpp_take() {
    if (!cpp_) return;
    std::vector<std::function<void(App&)>> done;
    {
        std::lock_guard lock(cpp_->mu);
        done.swap(cpp_->done);
    }
    cpp_->running -= std::min(cpp_->running, done.size());
    if (!cpp_->running) cpp_->threads.clear();  // (each has ended, or is about to)
    for (auto& f : done) f(*this);
    dirty_ = true;
}

bool App::cpp_busy() const { return cpp_ && cpp_->running > 0; }

// ---------------------------------------------------------------- optimisation remarks

// "Read the optimisation remarks…": the file in front, if it is one; else a
// folder chosen (the build folder to begin with), every .opt.yaml in it.
void App::remarks_pick() {
    if (const Doc* d = pane_->doc; d && d->ed.path.ends_with(".opt.yaml")) return remarks_open(d->ed.path);
    find_choose(kFindFolder, "Optimisation remarks in", build_root().empty() ? std::string() : build_root() + "/", [this](const std::string& path) {
        if (!path.empty()) remarks_open(path);
    });
}

// The remarks in a file, or in every .opt.yaml under a folder: what was
// not done, as problems (Builds::build_read); and every remark, as a table
// of them by pass (a TSV in blit's cache, whose Place column Enter goes to).
void App::remarks_open(const std::string& given) {
    if (is_remote(given)) return notify("Optimisation remarks are read from this machine");
    std::string path = full_path(given);
    while (path.size() > 1 && path.back() == '/') path.pop_back();
    build_read(path);
    cpp_job([path](std::stop_token stop) -> std::function<void(App&)> {
        const std::vector<std::string> files = fs_kind(path) == 2 ? files_under(path, {".opt.yaml"}, 8, 5000) : std::vector<std::string>{path};
        std::vector<std::pair<std::string, Remark>> all;
        for (const std::string& f : files) {
            if (stop.stop_requested()) return {};
            std::string text, why;
            if (!fs_read_whole(f, &text, &why, 512ull << 20, stop) || !looks_like_remarks(text)) continue;
            const std::string target = remarks_target(f), dir = parent_of(f);
            for (Remark& r : parse_remarks(text, 200000 - std::min<size_t>(all.size(), 200000))) {
                // (A relative place from the folder of its file, or one above it, where it is.)
                if (!r.file.empty() && r.file[0] != '/') {
                    std::string at = dir;
                    for (int up = 0; up < 4; ++up) {
                        if (fs_kind(at + "/" + r.file) == 1) {
                            r.file = at + "/" + r.file;
                            break;
                        }
                        if (at == "/" || at.empty()) break;
                        at = parent_of(at);
                    }
                }
                all.emplace_back(target, std::move(r));
            }
        }
        if (all.empty()) return [path](App& a) { a.notify("No optimisation remarks in " + path + " (-fsave-optimization-record writes them)", 1); };
        const std::string base = path.substr(path.find_last_of('/') + 1);
        const std::string tsv = cache_dir() + "/remarks/" + base + " remarks.tsv";
        std::string err;
        if (!fs_mkdirs(parent_of(tsv), &err) || !fs_write(tsv, remarks_table(all), &err)) return [err](App& a) { a.notify("Cannot write the remarks' table: " + err, 1); };
        return [tsv](App& a) { a.table_open(tsv); };
    });
}

// ---------------------------------------------------------------- coverage from a file

void App::coverage_pick() {
    const std::string root = build_root();
    find_choose(kFindOpen, "Coverage (lcov, gcov's, coverage.py's)", root.empty() ? std::string() : root + "/", [this](const std::string& path) {
        if (!path.empty()) coverage_open(path);
    });
}

// A coverage file read (here, or another machine's), and shown as a run's
// with coverage is: the project's own files of it.
void App::coverage_open(const std::string& given) {
    const std::string path = is_remote(given) ? given : full_path(given);
    std::string root = build_root();
    if (root.empty()) root = parent_of(path);
    cpp_job([path, root](std::stop_token stop) -> std::function<void(App&)> {
        std::string text, why, kind;
        if (!fs_read_whole(path, &text, &why, 512ull << 20, stop)) return [path, why](App& a) { a.notify("Cannot read " + path + ": " + why, 1); };
        std::string host, there;
        const bool remote = split_remote(path, &host, &there);
        std::vector<std::pair<std::string, FileCoverage>> files = parse_coverage_file(text, parent_of(remote ? there : path), &kind);
        if (remote)
            for (auto& [p, c] : files)
                if (p.starts_with('/')) p = remote_path(host, p);
        const std::string name = path.substr(path.find_last_of('/') + 1);
        if (kind.empty()) return [name](App& a) { a.notify(name + " is not coverage blit reads (lcov, gcov's JSON or text, coverage.py's JSON)", 1); };
        return [files = std::move(files), root, name, kind](App& a) mutable {
            size_t hit = 0, all = 0;
            for (const auto& [p, c] : files)
                if (p.starts_with(root + "/")) hit += c.hit.size(), all += c.hit.size() + c.missed.size();
            const size_t n = a.test_take_coverage(std::move(files), root);
            a.notify(n ? name + " (" + kind + "): " + std::to_string(static_cast<int>(100.0 * static_cast<double>(hit) / static_cast<double>(std::max<size_t>(all, 1)) + 0.5)) +
                             "% of the lines in " + std::to_string(n) + (n == 1 ? " file" : " files")
                       : name + " (" + kind + ") has no coverage of " + root);
        };
    });
}

}  // namespace blit
