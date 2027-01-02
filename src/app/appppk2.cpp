// A Nordic PPK2's power trace (M18): the board's current (and the PPK2's
// eight logic inputs) recorded by blit's helper, blit_ppk2.py, and drawn
// in a wave tab that follows it as it comes, the current a plot.
//
// The helper (ppk2.hpp: what it is, how it is written out and started)
// writes a VCD of blit's plots (streamplot.hpp's "blit plot" version): the
// current in microamps, averaged to `rate` samples a second from the PPK2's
// 100,000 (each at its last sample's time), its lowest and highest in each
// too, and D0 to D7 at each change. It prints a line now and then as it
// writes; each tells the wave tab to read on (once it is on show).
#include <unistd.h>

#include <atomic>
#include <cctype>
#include <cerrno>
#include <cmath>
#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <memory>
#include <mutex>
#include <string>
#include <vector>

#include "appppk2.hpp"
#include "build.hpp"
#include "energy.hpp"
#include "fsio.hpp"
#include "job.hpp"
#include "json.hpp"
#include "missing.hpp"
#include "plotcsv.hpp"
#include "ppk2.hpp"
#include "remote.hpp"
#include "runfeed.hpp"
#include "wake.hpp"

namespace blit {

// What a recording has to say, from the job's thread.
struct Ppk2Feature::Ppk2Ui {
    std::unique_ptr<Jobs> jobs;
    u64 job = 0;
    bool running = false;
    std::atomic<bool> starting{false};  // (started, and neither recording yet nor ended: what settle waits for)
    std::atomic<bool> stopping{false};  // (told to stop, and not yet ended: what settle waits for too, its file written to its end by then)
    std::string path, python;
    std::mutex mu;  // (the rest)
    bool wrote = false;
    std::vector<std::pair<std::string, int>> said;
    bool ended = false;
    int code = 0;
    std::string err;
    std::string port;  // (as the helper said it; the main thread's)
    std::vector<std::function<void(std::string)>> gone;  // (told once it has ended: devicedesk.hpp)
};

// The commit a recording was made at, in a file beside it: its energy may be
// worked out days later, with another commit checked out or another project open.
static std::string made_at_path(const std::string& recording) { return recording + ".commit"; }

static void made_at_write(const std::string& recording, const std::string& root) {
    const GitHead h = git_head_read(root);
    if (h.commit.empty()) return;
    json::Writer w;
    w.begin_object().member("v", 1).member("root", root).member("commit", h.commit).member("branch", h.branch).end_object();
    std::string err;
    (void)fs_write(made_at_path(recording), w.out + "\n", &err);  // (without it the recording is as good: only its energy is kept at no commit)
}

// Its energy kept there, for "What changed": the commit ("": none is known, or it could not be kept).
static std::string made_at_keep(const std::string& recording, const EnergyReport& report) {
    std::string text;
    json::Doc doc;
    if (!fs_read(made_at_path(recording), &text, 64u << 10) || !doc.parse(text)) return {};
    GitHead h;
    h.commit = doc.root()["commit"].str(), h.branch = doc.root()["branch"].str();
    return feed_keep_metrics(std::string(doc.root()["root"].str()), h, energy_metrics(report)) ? h.commit : std::string();
}

// A recording holds the PPK2: not asked to stop for something else (it would
// be cut short), but stopped from the Devices tab.
Ppk2Feature::Ppk2Feature(PanelHost& panels, TaskRunner& tasks, Status& status, Workspace& workspace, BuildAccess& build, DeviceAccess& devices, WriteAccess& writes)
    : panels_(panels), tasks_(tasks), status_(status), workspace_(workspace), build_(build), devices_(devices), writes_(writes) {
    devices_.devices().holder({
        .name = "ppk2",
        .claims =
            [this] {
                std::vector<DeviceClaim> out;
                if (ui_ && ui_->running) out.push_back(claim());
                return out;
            },
        .let_go =
            [this](const DeviceClaim&, std::function<void(std::string)> gone) {
                if (!ui_ || !ui_->running) return gone({});
                ui_->gone.push_back(std::move(gone));
                stop();
            },
        .take_back = {},
    });
}

DeviceClaim Ppk2Feature::claim() const {
    DeviceClaim c;
    c.device.kind = "ppk2";
    if (ui_ && !ui_->port.empty()) c.device.ports.push_back(ui_->port);
    c.what = "recording the board's current";
    c.busy = "it is recording";
    return c;
}

void Ppk2Feature::record() {
    if (!status_.hardware_armed("record with the PPK2 (it can power the board)")) return;
    if (ui_ && ui_->running) return status_.notify("The PPK2 is recording already (\"Stop recording the PPK2\" stops it)");
    std::vector<std::string> items = {
        "Ampere meter: the board powered on its own, at 3.3 V",
        "Ampere meter: the board powered on its own, at 1.8 V",
        "Source meter: the PPK2 powers the board at 3.3 V",
        "Source meter: the PPK2 powers the board at 1.8 V",
    };
    auto go = [this](const std::string& text) {
        // "ampere 3000", "source 1800", or one of the items.
        const bool source = text.find("ource") != std::string::npos;
        int mv = 0;
        if (const size_t v = text.find(" V"); v != std::string::npos) {
            size_t b = v;
            while (b > 0 && (std::isdigit(static_cast<unsigned char>(text[b - 1])) || text[b - 1] == '.')) --b;
            mv = static_cast<int>(std::lround(std::atof(text.substr(b, v - b).c_str()) * 1000));
        } else {
            for (size_t i = 0; i < text.size(); ++i)
                if (std::isdigit(static_cast<unsigned char>(text[i]))) {
                    mv = std::atoi(text.c_str() + i);
                    break;
                }
        }
        if (mv < 800 || mv > 5000) return status_.refuse("The PPK2's voltage is 0.8 V to 5 V (in millivolts: source 3300, ampere 1800)");
        start(source, mv);
    };
    status_.choose("PPK2", items, [items, go](int i) {
        if (i >= 0 && static_cast<size_t>(i) < items.size()) go(items[static_cast<size_t>(i)]);
    });
    status_.choose_typed(go);
}

void Ppk2Feature::start(bool source, int mv) {
    if (!status_.hardware_armed("start the PPK2 (it can power the board)")) return;
    if (cache_dir().empty()) return status_.notify("No HOME: nowhere to keep the PPK2's recording", 1);
    Ppk2Ask ask;
    ask.source = source, ask.mv = mv;
    std::string why;
    const std::string out_dir = cache_dir() + "/numbers";
    if (!fs_mkdirs(out_dir, &why)) return status_.notify("Cannot make " + out_dir + ": " + why, 1);
    static u32 made = 0;
    const std::string path = out_dir + "/ppk2-" + std::to_string(::getpid()) + "-" + std::to_string(++made) + ".vcd";
    ask.out = path;
    JobSpec spec;
    if (!ppk2_command(ask, &spec.argv, &why)) return status_.notify(why, 1);
    if (!fs_write(path, "", &why)) return status_.notify("Cannot write " + path + ": " + why, 1);  // (empty: the tab waits for its header)
    if (!ui_) ui_ = std::make_shared<Ppk2Ui>();
    Ppk2Ui& u = *ui_;
    u.port.clear();
    if (const std::string who = devices_.devices().in_the_way(claim(), "ppk2"); !who.empty()) return status_.notify("The PPK2 is in use: " + who, 1);
    if (!u.jobs) u.jobs = std::make_unique<Jobs>();
    {
        std::lock_guard lock(u.mu);
        u.said.clear(), u.ended = false, u.wrote = false, u.err.clear(), u.code = 0;
    }
    u.path = path;
    u.starting = true;
    u.stopping = false;
    u.python = spec.argv.front();
    spec.stream_out = spec.stream_err = true;
    std::weak_ptr<Ppk2Ui> w = ui_;
    spec.sink = [w](JobEvent&& e) {
        const std::shared_ptr<Ppk2Ui> ui = w.lock();
        if (!ui) return;
        {
            std::lock_guard lock(ui->mu);
            if (e.kind == JobEvent::kOut) {
                ui->wrote = true;
                // (Its first line, and its last, said; the others are its ticks.)
                for (size_t at = 0; at < e.out.size();) {
                    size_t nl = e.out.find('\n', at);
                    if (nl == std::string::npos) nl = e.out.size();
                    const std::string line = e.out.substr(at, nl - at);
                    if (line.starts_with("recording ") || line.starts_with("stopped ")) ui->said.emplace_back("PPK2: " + line, 0), ui->starting = false;
                    at = nl + 1;
                }
            } else if (e.kind == JobEvent::kErr) {
                ui->err += e.out + e.err;
            } else {
                ui->ended = true, ui->starting = false, ui->stopping = false;
                ui->code = e.code;
                ui->err += e.err;
                ui->wrote = true;
            }
        }
        post_wake(Wake::kPower);
    };
    u.job = u.jobs->start(std::move(spec));
    u.running = true;
    const std::string* open = workspace_.open_folder();
    if (const std::string root = open ? *open : workspace_.build_root(); !root.empty())
        tasks_.job_at(is_remote(root), [path, root](std::stop_token) -> std::function<void()> {
            made_at_write(path, root);
            return {};
        });
    panels_.show_waves(path, false, false);
    const std::string name = std::string("Recording the PPK2's current (") + (source ? "source meter, " : "ampere meter, ") + std::to_string(mv) + " mV)";
    running_jobs().begin({.name = name, .kind = "recording", .note = name + "\xE2\x80\xA6", .key = "ppk2", .live = [w] {
        const std::shared_ptr<Ppk2Ui> ui = w.lock();
        return ui && ui->running;
    }, .stop = [this] { stop(); }});
    status_.notify(name + "\xE2\x80\xA6");
}

void Ppk2Feature::stop() {
    if (!ui_ || !ui_->running) return status_.notify("The PPK2 is not recording");
    ui_->stopping = true;
    ui_->jobs->stop(ui_->job);
}

// What the helper said: the wave tab told to read on, its lines and its end said.
void Ppk2Feature::done() {
    if (!ui_) return;
    Ppk2Ui& u = *ui_;
    bool wrote = false, ended = false;
    int code = 0;
    std::string err;
    std::vector<std::pair<std::string, int>> said;
    {
        std::lock_guard lock(u.mu);
        std::swap(wrote, u.wrote);
        said.swap(u.said);
        if (u.ended) ended = true, u.ended = false, code = u.code, err = u.err;
    }
    if (wrote) panels_.waves_changed(u.path);
    for (auto& [text, level] : said) {
        if (constexpr std::string_view kStart = "PPK2: recording "; text.starts_with(kStart)) u.port = text.substr(kStart.size(), text.find(',') - kStart.size());
        status_.notify(text, level);
    }
    if (!ended) return;
    u.running = false;
    for (const auto& gone : std::exchange(u.gone, {})) gone({});
    while (!err.empty() && (err.back() == '\n' || err.back() == '\r')) err.pop_back();
    if (const size_t nl = err.rfind('\n'); nl != std::string::npos) err = err.substr(nl + 1);
    if (code == 3) {
        missing_note("blit-ppk2:python", "");
        status_.notify("The PPK2 helper's Python packages are not installed (" + (err.empty() ? std::string("ppk2-api, pyserial") : err) + "): blit offers to install them", 1);
    } else if (code == -1) {
        status_.notify("The PPK2's helper could not start (its Python: " + u.python + ")", 1);
    } else if (code != 0 && code != 128 + 15) {
        status_.notify("The PPK2 stopped" + (err.empty() ? std::string(" (status ") + std::to_string(code) + ")" : ": " + err), 1);
    }
}

std::string Ppk2Feature::last_recording() {
    std::string path = ui_ ? ui_->path : std::string();
    if (path.empty()) {
        std::error_code ec;
        i64 newest = 0;
        for (const auto& e : std::filesystem::directory_iterator(cache_dir() + "/numbers", ec)) {
            const std::string n = e.path().filename().string();
            if (!n.starts_with("ppk2-") || !n.ends_with(".vcd")) continue;
            if (const i64 when = file_stamp(e.path().string()); when > newest) newest = when, path = e.path().string();
        }
    }
    if (path.empty()) status_.notify("No PPK2 recording yet: \"Record the board's current with a PPK2\u2026\" makes one");
    return path;
}

std::array<std::string, 8> Ppk2Feature::input_names() const {
    const BuildTask* c = build_.run_config();
    return c && c->board.set ? c->board.ppk2_inputs : std::array<std::string, 8>{};
}

// A recording read a piece at a time, each given to `take` (false: no more is
// wanted). "", or why it could not be read. (An hour's is gigabytes: a worker's.)
static std::string recording_read(const std::string& path, const std::stop_token& stop, const std::function<bool(std::string_view)>& take) {
    std::FILE* const f = std::fopen(path.c_str(), "rb");
    if (!f) return "Cannot read " + path;
    std::vector<char> part(1u << 20);
    for (size_t n; !stop.stop_requested() && (n = std::fread(part.data(), 1, part.size(), f)) > 0;)
        if (!take({part.data(), n})) break;
    const bool bad = std::ferror(f);
    std::fclose(f);
    return bad ? "Cannot read " + path : std::string();
}

// "Show the energy per region": the last PPK2 recording joined with its
// logic inputs, the run configuration's board naming them.
void Ppk2Feature::energy() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { energy(); });  // (the board's names for its inputs read first)
    const std::string path = last_recording();
    if (path.empty()) return;
    if (adding_up_) return status_.notify("The recording's energy is being added up already");
    const std::array<std::string, 8> names = input_names();
    const bool whole = !ui_ || !ui_->running;
    const std::string from = std::string("From `") + path.substr(path.rfind('/') + 1) + "`" + (whole ? "" : " (still recording: to now)") + ".";
    const std::string note = "Adding up the recording's energy\u2026";
    status_.notify(note);
    adding_up_ = true;
    tasks_.job([this, path, names, from, note, whole](std::stop_token stop) -> std::function<void()> {
        EnergyReader reader(3300, names);
        std::string why = recording_read(path, stop, [&](std::string_view part) { return reader.feed(part); });
        const std::string out = cache_dir() + "/numbers/energy.md";
        const EnergyReport report = reader.report();
        const std::string commit = why.empty() && whole && !stop.stop_requested() ? made_at_keep(path, report) : std::string();
        const std::string kept = commit.empty() ? std::string() : " Kept at `" + commit.substr(0, 10) + "`, where it was recorded, for \"What changed\".";
        if (std::string e; why.empty() && !stop.stop_requested() && !fs_write(out, energy_markdown(report, from + kept), &e)) why = "Could not write " + out + ": " + e;
        return [this, note, why, out] {
            adding_up_ = false;
            status_.unnotify(note);
            if (!why.empty()) return status_.notify(why, 1);
            (void)panels_.open_report(out, nullptr);
        };
    });
}

// "Save the PPK2 recording as CSV…": the last recording's samples (one still
// under way: those to now), written beside the file and put in its place.
void Ppk2Feature::save_csv() {
    if (!workspace_.build_root().empty() && !build_.built_for(workspace_.build_root())) return build_.when_built([this] { save_csv(); });
    const std::string from = last_recording();
    if (from.empty()) return;
    if (saving_) return status_.notify("A PPK2 recording is being saved already");
    csv_path_ask(workspace_, status_, writes_, "Save the recording's samples", "ppk2", [this, from](const std::shared_ptr<FileWrite>& to) -> std::string {
        const std::string path = to->path;
        if (is_remote(path)) return "A recording is saved on this machine only";
        const std::string note = "Saving the recording's samples\u2026";
        status_.notify(note);
        saving_ = true;
        tasks_.job([this, from, to, path, note, names = input_names()](std::stop_token stop) -> std::function<void()> {
            EnergyCsv csv(names);
            const std::string part = to->part();
            std::string why, text;
            std::FILE* const out = std::fopen(part.c_str(), "wb");
            if (!out) {
                why = "Cannot write " + path + ": " + std::strerror(errno);
            } else {
                bool wrote = true, recording = true;
                const auto put = [&] {
                    wrote = std::fwrite(text.data(), 1, text.size(), out) == text.size();
                    text.clear();
                    return wrote;
                };
                why = recording_read(from, stop, [&](std::string_view bytes) { return (recording = csv.feed(bytes, &text)) && put(); });
                csv.end(&text);
                if (why.empty() && !recording) why = "Not a PPK2 recording: " + from;
                if (wrote) put();
                const int failed = errno;
                if (std::fclose(out) != 0 || !wrote) why = "Cannot write " + path + ": " + std::strerror(wrote ? errno : failed);
                if (stop.stop_requested()) why = "Not saved: blit is quitting";
                if (!why.empty()) to->drop_part();
                else if (!to->put_part(&why)) why = "Cannot write " + path + ": " + why;
            }
            return [this, to, note, why, path, n = csv.samples()] {
                saving_ = false;
                status_.unnotify(note);
                if (!why.empty()) return status_.notify(why, 1);
                writes_.write_kept(std::move(*to));
                status_.notify("Saved " + std::to_string(n) + (n == 1 ? " sample to " : " samples to ") + path);
            };
        });
        return {};
    });
}

bool Ppk2Feature::busy() const { return adding_up_ || saving_ || (ui_ && ui_->jobs && (ui_->starting || ui_->stopping || ui_->jobs->waiting())); }

}  // namespace blit
