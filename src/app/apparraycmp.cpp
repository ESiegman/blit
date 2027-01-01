// "Compare two arrays…" (arraycmp.hpp): a result against a reference, with
// a tolerance; the report in the Docs tab, and where they differ as a
// picture (|A - B| as a .npy, opened in the inspector) for one of two
// dimensions or more. And a result in lower precisions against the full one
// (arrayformats.hpp), from files that are there or made by a command run
// once in each format.
#include "apparraycmp.hpp"

#include <algorithm>
#include <stop_token>
#include <stop_token>
#include <utility>

#include "arraycmp.hpp"
#include "arrayformats.hpp"
#include "doc.hpp"
#include "engine.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "json.hpp"
#include "npy.hpp"
#include "pyarrays.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {
std::string file_name(std::string_view path) { return std::string(path_base(path)); }
constexpr u64 kMostBytes = 1ull << 31;

// The page of a full array and its lower ones; false and why. (Off the main thread for files of another machine's.)
bool page_of(const std::string& full, const std::string& full_type, const std::vector<FormatFile>& files, std::string* md, std::string* why) {
    std::string bytes;
    if (!fs_read(full, &bytes, kMostBytes)) return *why = "Cannot read " + full, false;
    NumArray a;
    if (!array_read(full, bytes, full_type, &a, why)) return why->insert(0, file_name(full) + ": "), false;
    std::vector<FormatResult> results;
    for (const FormatFile& f : files) {
        bytes.clear();
        if (!fs_read(f.path, &bytes, kMostBytes)) return *why = "Cannot read " + f.path, false;
        FormatResult r{f.format, file_name(f.path), {}};
        const bool own = f.path.ends_with(".npy");
        if (!array_read(f.path, bytes, own ? f.format.text() : format_file_type(bytes.size(), a.v.size(), f.format), &r.got, why)) return why->insert(0, r.name + ": "), false;
        results.push_back(std::move(r));
    }
    *md = formats_markdown(file_name(full), a, results);
    return true;
}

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
        if (fs_mkdirs(dir, &err) && fs_write(out.picture, npy_write(a.shape, d.diff), &err)) out.report += "|A - B| as a picture: `" + out.picture + "`\n";
        else out.picture.clear();
    }
    return out;
}
}  // namespace

struct ArrayCmpFeature::Runs {
    std::stop_source run;
    bool busy = false;
    std::string said;  // (its message, gone at the end)
    RunHandle kept;    // (the runs under way, for Recent runs)
    std::string files, command, result = "out-{format}.npy", formats = "f32 f16 bf16 e4m3";  // (what was typed last)
};

ArrayCmpFeature::ArrayCmpFeature(BufferAccess& docs, PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, NotebookAccess& notebooks)
    : docs_(docs), panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), notebooks_(notebooks), runs_(std::make_unique<Runs>()) {
    finished_runs().maker("formats", {.again = [this](const FeedRun& r) {
                                          json::Doc ask;
                                          if (!ask.parse(r.ask) || ask.root()["v"].integer() != 1) return status_.notify("How " + r.name + " was made was kept by another blit: \"Run a command in each number format\" makes one", 1);
                                          if (runs_->busy) return formats_run_ask();  // (which says so)
                                          formats_run(r.dir, r.cmd, std::string(ask.root()["result"].str()), std::string(ask.root()["formats"].str()));
                                      },
                                      .open = [this](const FeedRun&, const RunFile& f) { panels_.open_report(f.path, nullptr); }});
}
ArrayCmpFeature::~ArrayCmpFeature() = default;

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

// ---- in a running Python (pyarrays.hpp)

bool ArrayCmpFeature::ask_python(const std::string& ask, std::function<void(const std::string&)> then) {
    const Doc* const d = docs_.front_doc();
    if (notebooks_.nb_python(d->ed.buf.line_of(d->ed.cursor()), py_arrays_source(), ask, [this, then = std::move(then)](bool ok, const std::string& said) {
            if (ok) then(said);
            else status_.notify("The arrays could not be looked at: " + said, 1);
        }))
        return true;
    status_.notify("No arrays to compare: run a cell of the notebook or note first (its kernel must be idle), or pause a Python program in the debugger", 1);
    return false;
}

void ArrayCmpFeature::live_ask() {
    ask_python(py_array_ask_list(), [this, here = notebooks_.nb_expr_at_cursor()](const std::string& said) {
        const auto all = std::make_shared<const std::vector<PyArray>>(py_array_list(said));
        // One of those there, or any expression typed.
        auto pick = [this, all](const std::string& prompt, const std::string& first, const std::string& but, std::function<void(const std::string&)> then) {
            std::vector<std::string> items, names;
            for (const PyArray& a : *all) {
                if (a.name == but) continue;
                const auto at = a.name == first ? 0 : static_cast<std::ptrdiff_t>(items.size());
                items.insert(items.begin() + at, a.name + "  " + a.words), names.insert(names.begin() + at, a.name);
            }
            status_.choose(prompt, std::move(items), [names, then](int k) {
                if (k >= 0 && static_cast<size_t>(k) < names.size()) then(names[static_cast<size_t>(k)]);
            });
            status_.choose_typed([then](const std::string& t) {
                if (const std::string_view e = str_trim(t); !e.empty()) then(std::string(e));
            });
        };
        pick("The array to check, A (or an expression)", here, {}, [this, pick](const std::string& a) {
            pick("The reference, B, for " + a + " (or an expression)", {}, a, [this, a](const std::string& b) {
                status_.ask("Tolerance (rtol=1e-5 atol=1e-8, or ulp=4)", live_tol_, [this, a, b](const std::string& t) {
                    live_tol_ = t;
                    live_run(a, b, t);
                });
            });
        });
    });
}

void ArrayCmpFeature::live_run(const std::string& a, const std::string& b, const std::string& tol_text) {
    ArrayTolerance tol;
    if (std::string why; !read_tolerance(tol_text, &tol, &why)) return status_.refuse(why);
    if (!ask_python(py_array_ask_compare(a, b, tol), [this, a, b, tol](const std::string& said) {
            std::string why;
            const std::string md = py_array_compare_markdown(a, b, tol, said, &why);
            if (md.empty()) return status_.notify("Not compared: " + why, 1);
            panels_.open_page("Compare: " + a + ", " + b, md);
            // (The page's own first sentence.)
            const size_t from = md.find("\n\n**") + 4, to = md.find("**", from);
            const bool same = md.compare(from, 4, "All ") == 0;
            status_.notify(md.substr(from, to - from - 1), same ? 0 : 1);
        }))
        return;
    status_.notify("Comparing " + a + " with " + b + "\xE2\x80\xA6");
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
    if (!read_tolerance(rest, &tol, &why)) return status_.refuse(why);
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

// ---- in lower precisions

void ArrayCmpFeature::formats_ask() {
    const std::string start = workspace_.build_root();
    status_.ask_file("The result in full precision (.npy, .csv, .txt, raw .f32/.f64/.bin)", start.empty() ? std::string() : start + "/", [this](const std::string& a) {
        if (a.empty()) return;
        const std::string full = is_remote(a) ? a : full_path(a);
        status_.ask("Computed in lower ones, in the same folder (f16=a.npy bf16=b.npy e4m3=c.bin; empty: what rounding costs)", runs_->files, [this, full](const std::string& typed) -> std::string {
            std::vector<FormatFile> files;
            std::string type, why;
            if (!format_files_parse(typed, &files, &type, &why)) return why;
            runs_->files = typed;
            for (FormatFile& f : files)
                if (!f.path.starts_with('/') && !is_remote(f.path)) f.path.insert(0, full.substr(0, full.find_last_of('/') + 1));
            formats_page(full, type, files);
            return {};
        });
    });
}

void ArrayCmpFeature::formats_page(const std::string& full, const std::string& full_type, const std::vector<FormatFile>& files) {
    std::string md, why;
    if (!page_of(full, full_type, files, &md, &why)) return status_.refuse(why);
    panels_.open_page("Precisions: " + file_name(full), md);
}

void ArrayCmpFeature::formats_run_ask() {
    if (runs_->busy) return status_.notify_act(runs_->said, 0, "Stop them", [this] { formats_stop(); });
    if (workspace_.build_root().empty()) return status_.notify("No folder open", 1);
    status_.ask("The command, with {format} where it is told the number format (./sim --type {format} -o out-{format}.npy)", runs_->command, [this](const std::string& command) {
        if (str_trim(command).empty()) return;
        status_.ask("The file its result is written to", runs_->result, [this, command](const std::string& result) {
            status_.ask("The formats, the full one first (bf16=NAME: what the command calls it)", runs_->formats, [this, command, result](const std::string& formats) { formats_run(workspace_.build_root(), command, result, formats); });
        });
    });
}

void ArrayCmpFeature::formats_run(const std::string& root, const std::string& command, const std::string& result, const std::string& formats) {
    Runs& r = *runs_;
    if (r.busy) return;
    FormatRunAsk ask;
    std::string why;
    if (!format_run_parse(command, result, formats, &ask, &why)) return status_.refuse(why);
    r.command = command, r.result = result, r.formats = formats;
    std::string host, there = root;
    if (std::string h, t; split_remote(there, &h, &t)) host = h, there = t;
    r.busy = true;
    r.said = "Running the command in " + std::to_string(ask.formats.size()) + " number formats\xE2\x80\xA6";
    status_.notify(r.said);
    FeedRun feed;
    feed.kind = "check", feed.maker = "formats", feed.name = "Number formats of " + ask.command, feed.cmd = ask.command;
    feed.ask = "{\"v\":1,\"result\":" + json::quoted(result) + ",\"formats\":" + json::quoted(formats) + "}";
    r.kept = finished_runs().begin(root, std::move(feed));
    r.run = tasks_.job(JobFacts{.name = "Runs in " + std::to_string(ask.formats.size()) + " number formats", .kind = "check", .machine = host, .note = r.said, .waits = {"runs in each number format"}}, [this, ask, host, there](std::stop_token stop) -> std::function<void()> {
        FormatRunSaid said;
        std::string why_not, md, full;
        const bool ran = engine_script(host, there, format_run_script(ask), {}, stop, [&](std::string_view l) { said.line(l, ask); }, &why_not);
        if (ran && !said.failed.empty()) why_not = said.failed;
        if (ran && why_not.empty() && said.files.size() < ask.formats.size()) why_not = "The runs did not come to their end";
        if (ran && why_not.empty()) {
            if (!host.empty())
                for (FormatFile& f : said.files) f.path = remote_path(host, f.path);
            const FormatFile first = said.files[0];
            full = first.path;
            said.files.erase(said.files.begin());
            page_of(full, first.format.bits == 64 ? "f8" : "f4", said.files, &md, &why_not);
        }
        return [this, ran, why_not, md = std::move(md), command = ask.command] {
            runs_->busy = false;
            status_.unnotify(runs_->said);
            if (const RunHandle kept = std::exchange(runs_->kept, nullptr)) {
                FeedRun& k = kept->run;
                k.stopped = why_not.empty() && !ran, k.status = k.stopped ? -1 : why_not.empty() ? 0 : 1;
                if (k.status == 1) k.summary = why_not, k.log = why_not + "\n";
                if (k.status == 0) k.log = md, kept->results.push_back({"precisions.md", {}, md, {}});
                finished_runs().end(kept);
            }
            if (!why_not.empty()) return status_.notify(why_not, 1);
            if (!ran) return status_.notify("The runs were stopped");
            panels_.open_page("Precisions: " + command, md);
            status_.redraw();
        };
    });
}

bool ArrayCmpFeature::busy() const { return runs_->busy; }

void ArrayCmpFeature::formats_stop() {
    if (!runs_->busy) return status_.notify("No command is being run in each number format");
    runs_->run.request_stop();
}

}  // namespace blit
