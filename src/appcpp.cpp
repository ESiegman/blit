// C and C++ depth (milestone 23): the tools' results read on workers and
// put to use on the main thread. Clang's optimisation remarks as problems
// (what it did not do) and as a table of every remark by pass.
#include <algorithm>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "fsio.hpp"
#include "remarks.hpp"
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

}  // namespace blit
