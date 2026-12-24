// Sleep, wakes and battery life (apppower.hpp): a recording is read and
// worked out on a worker, with .blit/power.json, the board's names for the
// inputs, and what the monitors open have heard; then its waves, with the
// states over the current, are shown beside a page of what drains it.
#include "apppower.hpp"

#include <algorithm>
#include <cmath>
#include <filesystem>
#include <vector>

#include "build.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "powerlife.hpp"
#include "remote.hpp"
#include "streamtab.hpp"
#include "strutil.hpp"
#include "timebus.hpp"
#include "wavetabs.hpp"

namespace blit {

namespace {

constexpr const char* kFile = ".blit/power.json";
constexpr u64 kMost = 1ull << 30;

// Whether a file has a current in it, by its beginning.
bool has_current(const std::string& path) {
    std::string head;
    if (is_remote(path) || !fs_read(path, &head, 64u << 10)) return false;
    if (path.ends_with(".vcd")) return power_trace_vcd(head);
    if (!path.ends_with(".csv")) return false;
    PowerTrace t;
    std::vector<std::string> others;
    std::string why;
    return power_trace_read(head, {}, &t, &others, &why) || !others.empty();
}

// The last recording blit made: a PPK2's, or an instrument's readings.
std::string last_recording() {
    std::vector<std::pair<std::filesystem::file_time_type, std::string>> found;
    std::error_code ec;
    for (const auto& e : std::filesystem::directory_iterator(cache_dir() + "/numbers", ec)) {
        const std::string n = e.path().filename().string();
        std::error_code e2;
        const auto when = e.last_write_time(e2);
        if (!e2 && n.ends_with(".vcd") && !n.starts_with("power-")) found.emplace_back(when, e.path().string());
    }
    std::ranges::sort(found, std::greater<>());
    for (const auto& [when, path] : found)
        if (has_current(path)) return path;
    return {};
}

}  // namespace

void PowerFeature::show() {
    Ask ask;
    if (Doc* const d = docs_.front_doc(); d && d->wave) {
        ask.path = WaveTabs::path(*d->wave);
        i64 zero = 0;
        if (const auto it = made_.find(ask.path); it != made_.end()) zero = it->second.second, ask.path = it->second.first;
        // (Lined up by hand, or shifted, on the shared time cursor.)
        if (const TimeBus::Source* const s = views_.time_bus().find(d->id); s && s->map.known) ask.placed = true, ask.unix_ns = s->map.to_bus(-zero);
    } else if (const std::string front = docs_.front_path(); front.ends_with(".csv")) {
        ask.path = front;
    }
    if (ask.path.empty() || !has_current(ask.path)) ask = {.path = last_recording()};
    if (ask.path.empty()) return status_.notify("No recording of a current yet: \"Record the board's current with a PPK2\xE2\x80\xA6\" makes one, \"Open a current recording\xE2\x80\xA6\" reads another meter's");
    work(std::move(ask));
}

void PowerFeature::open() {
    status_.ask_file("A current recording (a meter's CSV, or a VCD)", workspace_.default_workdir(), [this](const std::string& path) {
        if (path.empty()) return;
        if (is_remote(path)) return status_.notify("A current recording is read on this machine: copy it here first", 1);
        work({.path = path});
    });
}

void PowerFeature::edit() {
    const std::string root = workspace_.build_root();
    if (root.empty()) return status_.notify("Open the project's folder first: its sleep states and battery are in " + std::string(kFile), 1);
    const std::string path = root + "/" + kFile;
    std::string why;
    if (fs_kind(path) != 1 && (!fs_mkdirs(root + "/.blit", &why) || !fs_write(path, kPowerConfigExample, &why))) return status_.notify("Cannot write " + std::string(kFile) + ": " + why, 1);
    docs_.open_at(path, 0, 0);
}

void PowerFeature::work(Ask ask) {
    const std::string root = workspace_.build_root();
    if (!root.empty() && !build_.built_for(root)) return build_.when_built([this, ask] { work(ask); });  // (the board's names for its inputs read first)
    std::array<std::string, 8> names;
    if (const BuildTask* const c = build_.run_config(); c && c->board.set) names = c->board.ppk2_inputs;
    std::vector<PowerLogLine> heard;
    for (auto& [ns, text] : terms_.monitor_lines()) heard.push_back({static_cast<i64>(ns), std::move(text)});
    tasks_.job([this, ask = std::move(ask), root, names, heard = std::move(heard)](std::stop_token) mutable -> std::function<void()> {
        const std::string base(path_base(ask.path));
        auto failed = [this](std::string text) { return [this, text = std::move(text)] { status_.notify(text, 1); }; };
        PowerConfig config;
        std::string text, why;
        if (!root.empty() && fs_read(root + "/" + kFile, &text) && !power_config_read(text, &config, &why)) return failed(std::string(kFile) + ": " + why);
        if (!fs_read(ask.path, &text, kMost)) return failed("Cannot read " + ask.path);
        const bool cut = text.size() >= kMost;
        PowerTrace trace;
        std::vector<std::string> others;
        if (!power_trace_read(text, ask.signal.empty() ? config.signal : ask.signal, &trace, &others, &why)) {
            if (others.empty()) return failed(base + ": " + why);
            return [this, ask, others] {
                status_.choose("Which current", others, [this, ask, others](int i) mutable {
                    if (i < 0 || static_cast<size_t>(i) >= others.size()) return;
                    ask.signal = others[static_cast<size_t>(i)];
                    work(std::move(ask));
                });
            };
        }
        text = {};
        if (ask.placed) trace.timed = true, trace.unix_ns = ask.unix_ns;
        std::string log_why;
        if (!config.log_file.empty()) {
            const std::string at = config.log_file.starts_with('/') ? config.log_file : root + "/" + config.log_file;
            std::string log;
            if (!fs_read(at, &log, 256u << 20)) log_why = "The log " + config.log_file + " cannot be read.";
            else std::ranges::move(power_log_read(log), std::back_inserter(heard));
        }
        std::ranges::stable_sort(heard, {}, &PowerLogLine::unix_ns);
        PowerReport report = power_report(trace, config, names, heard);
        if (!report.why.empty()) return failed(base + ": " + report.why);
        if (!log_why.empty()) report.notes.insert(report.notes.begin(), {-1, log_why});
        if (cut) report.notes.insert(report.notes.begin(), {-1, "Only the first gigabyte of the recording is read: it goes on after this."});
        const std::string dir = cache_dir() + "/numbers", stem = base.substr(0, base.rfind('.'));
        const std::string waves = dir + "/power-" + stem + ".vcd", page = dir + "/power-" + stem + ".md";
        if (cache_dir().empty()) return failed("No HOME: nowhere to keep the page");
        std::string from = "From `" + base + "`";
        if (!others.empty() || !ask.signal.empty()) from += ", " + trace.name;
        const std::string md = power_markdown(report, config, from + ".");
        if (!fs_mkdirs(dir, &why) || !fs_write(waves, power_vcd(report, trace), &why) || !fs_write(page, md, &why)) return failed("Cannot write to " + dir + ": " + why);
        return [this, waves, page, md, source = ask.path, zero = static_cast<i64>(std::llround(trace.start * 1e9))] {
            made_[waves] = {source, zero};
            panels_.open_report(page, &md);
            panels_.show_waves(waves, true, true);  // (over the page's text, beside the page itself)
        };
    });
}

}  // namespace blit
