// (appcounters.hpp) Each command runs the Profile tab's program where it is,
// with its arguments, folder and environment, as a measurement that the tab's
// Stop ends (ProfileFeature::measure), and shows a page:
//
// - "Count a group of CPU counters…": the groups that LIKWID and perf have
//   for that CPU to choose from (countergroups.hpp).
// - "Place the Profile tab's program on the CPU's roofline": a chart, and its
//   numbers beside it (cpuroof.hpp). The ceilings are measured once a machine
//   and number of cores, and kept.
// - "Show the cache lines the program's threads contend for (perf c2c)": the
//   structs' fields marked in the code too (linecontend.hpp, appspeed.cpp).
// - "Show which memory node each allocation lands on" (memplace.hpp).
//
// What a machine cannot count is said, and the rest shown.
#include "appcounters.hpp"

#include <unistd.h>

#include <algorithm>
#include <functional>
#include <map>

#include "addrsrc.hpp"
#include "appprofile.hpp"
#include "appspeed.hpp"
#include "binfile.hpp"
#include "chart.hpp"
#include "config.hpp"
#include "countergroups.hpp"
#include "cpuroof.hpp"
#include "debuginfo.hpp"
#include "doc.hpp"
#include "docsaccess.hpp"
#include "finishedruns.hpp"
#include "fsio.hpp"
#include "headermove.hpp"
#include "imagetabs.hpp"
#include "json.hpp"
#include "linecontend.hpp"
#include "look.hpp"
#include "memplace.hpp"
#include "missing.hpp"
#include "profile.hpp"
#include "remote.hpp"
#include "shell.hpp"

namespace blit {

namespace {

constexpr int kProgramMs = 1'800'000;  // the most a program is given
constexpr int kAskMs = 60'000;         // and what only asks the machine
constexpr int kPlaceMs = 20;           // how often its memory's nodes are looked at
constexpr u64 kFileMost = u64{4} << 30;

std::string on(const std::string& host) { return host.empty() ? "this machine" : host; }

std::string ceilings_file(const std::string& host, u32 threads) { return cache_dir() + "/roofline/" + (host.empty() ? "here" : std::to_string(std::hash<std::string>{}(host))) + "-" + std::to_string(threads) + ".txt"; }

// A program or library that was loaded, with its debug information, or that kept apart from it.
ContendModule module_read(const std::string& path, const std::string& before, std::stop_token stop) {
    ContendModule m;
    m.path = path;
    const auto read = [&](const std::string& p) -> std::shared_ptr<const BinFile> {
        std::string bytes, why;
        if (!fs_read_whole(before + p, &bytes, &why, kFileMost, stop)) return nullptr;
        BinInput in;
        in.path = p;
        in.bytes = std::make_shared<const std::string>(std::move(bytes));
        return bin_read(std::move(in), &why);
    };
    std::shared_ptr<const BinFile> file = read(path);
    if (!file) return m;
    if (!DebugInfo::has(*file))
        for (const std::string& apart : debug_files_of(path, *file))
            if (const std::shared_ptr<const BinFile> its = read(apart); its && its->id == file->id && DebugInfo::has(*its)) {
                file = its;
                break;
            }
    std::string why;
    m.info = DebugInfo::read(file, stop, &why);
    if (file->elf) m.code = std::make_shared<const AddrSource>(file->elf);
    return m;
}

}  // namespace

struct CountersFeature::Roof {
    std::string name;
    RoofPlan plan;
    RoofMeasure measure;
    RoofCeilings ceilings;
    Chart chart;
    bool charted = false;
    u64 doc = 0, theme = 0, gen = 0;  // the chart's tab; the theme it is drawn in; how many times it was
};

void CountersFeature::runs_listed() {
    const auto measured = [this](const char* maker, std::function<void(const FeedRun&)> again) {
        finished_runs().maker(maker, {.again = [this, again = std::move(again)](const FeedRun& r) {
                                          if (profile_.target_again(r)) again(r);
                                      },
                                      .open = [this](const FeedRun&, const RunFile& f) { panels_.open_report(f.path, nullptr); }});
    };
    measured("counters", [this](const FeedRun& r) {
        json::Doc ask;
        const std::string tool(ask.parse(r.ask) ? ask.root()["tool"].str() : std::string_view());
        for (size_t i = 0; i < counter_tools().size(); ++i)
            if (tool == counter_tools()[i].name) return count({std::string(ask.root()["group"].str()), {}, i});
        status_.notify("How " + r.name + " was counted was kept by another blit: choose its group again", 1);
    });
    measured("roofline", [this](const FeedRun&) { roofline(); });
    measured("contention", [this](const FeedRun&) { contention(); });
    measured("places", [this](const FeedRun&) { places(); });
}

// ---------------------------------------------------------------- counter groups

bool CountersFeature::runs(MeasureRun* run) {
    if (!profile_.measure_run(run)) return false;
#if defined(__APPLE__)
    if (run->host.empty()) return status_.notify("The CPU's counters are read by Linux's perf and LIKWID: a Mac's are Instruments' own", 1), false;
#endif
    return true;
}

void CountersFeature::groups() {
    MeasureRun run;
    if (!runs(&run)) return;
    tasks_.job([this, run](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(run.dir, counter_list_script(), &out, kAskMs, stop);
        std::vector<std::string> none;
        std::vector<CounterGroup> groups = counter_list(out, &none);
        return [this, host = run.host, groups = std::move(groups), none = std::move(none)] {
            std::string missing;
            for (const std::string& n : none) missing += (missing.empty() ? "" : " and ") + n;
            if (groups.empty()) return status_.notify(missing.empty() ? "Neither LIKWID nor perf has counter groups for the CPU of " + on(host) : "No counter groups on " + on(host) + ": " + missing + (none.size() == 1 ? " is" : " are") + " not installed", 1);
            std::vector<std::string> items;
            for (const CounterGroup& g : groups) items.push_back(g.name + "  " + g.about + (g.about.empty() ? "" : "  ") + "(" + counter_tools()[g.tool].name + ")");
            status_.choose("Counter group", std::move(items), [this, groups](int i) {
                if (i >= 0 && static_cast<size_t>(i) < groups.size()) count(groups[static_cast<size_t>(i)]);
            });
            if (!missing.empty()) status_.find_ask_footer(missing + (none.size() == 1 ? " is" : " are") + " not installed on " + on(host) + ": its groups are not listed");
        };
    });
}

void CountersFeature::count(const CounterGroup& group) {
    MeasureRun run;
    if (!runs(&run)) return;
    const CounterTool* const tool = &counter_tools()[group.tool];
    const std::string doing = "Running " + run.name + " under " + tool->name + "'s " + group.name + "\xE2\x80\xA6";
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "counters", .name = std::string(tool->name) + "'s " + group.name});
    kept->more = ",\"tool\":" + json::quoted(tool->name) + ",\"group\":" + json::quoted(group.name);
    profile_.measure(doing, "counting " + run.name, run, kept, [this, kept, run, tool, group](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(run.dir, tool->run(group.name, run.command(), run.args), &out, kProgramMs, stop);
        CounterReading r = tool->read(out);
        if (r.group.empty()) r.group = group.name;
        const std::string md = counter_markdown(r, *tool, run.name);
        kept->file = "counters.md", kept->text = kept->log = md;
        if (!r.error.empty()) kept->failed = true, kept->summary = "not counted: " + r.error;
        return [this, name = run.name, why = r.error, title = group.name + ": " + run.name, by = std::string(tool->name) + "'s " + group.name, md] {
            panels_.open_page(title, md);
            if (!why.empty()) status_.notify(name + " was not counted: " + why, 1);
            else status_.notify(name + " counted under " + by);
        };
    });
}

// ---------------------------------------------------------------- the roofline

void CountersFeature::roofline(bool again) {
    MeasureRun run;
    if (!runs(&run)) return;
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "roofline", .name = "roofline"});
    profile_.measure("Counting " + run.name + " for its place on the CPU's roofline\xE2\x80\xA6", "placing " + run.name + " on the roofline", run, kept, [this, kept, run, again](std::stop_token stop) -> std::function<void()> {
        auto r = std::make_shared<Roof>();
        r->name = run.name;
        std::string out;
        fs_run(run.dir, roof_probe_script(), &out, kAskMs, stop);
        r->plan = roof_plan(roof_probe(out));
        out.clear();
        if (const std::string script = roof_count_script(r->plan, run.command(), run.args); !script.empty() && !stop.stop_requested()) fs_run(run.dir, script, &out, kProgramMs, stop);
        r->measure = roof_measure(r->plan, out);
        // The ceilings of as many cores as it kept busy: as they were measured before, or now.
        const u32 threads = r->measure.threads();
        const std::string known = ceilings_file(run.host, threads);
        std::string text, err;
        if (!again && fs_read(known, &text, 1u << 20)) r->ceilings = roof_ceilings(text);
        if ((r->ceilings.empty() || !r->ceilings.error.empty()) && !stop.stop_requested()) {
            text.clear();
            fs_run(run.dir, roof_bench_script(threads), &text, kAskMs * 5, stop);
            r->ceilings = roof_ceilings(text);
            if (r->ceilings.error.empty()) {
                (void)fs_mkdirs(known.substr(0, known.rfind('/')), &err);  // (not kept: measured again the next time)
                (void)fs_write(known, text, &err);
            }
        }
        r->charted = roof_chart(r->ceilings, r->measure, r->name, &r->chart);
        kept->file = "roofline.md", kept->text = kept->log = roof_markdown(r->plan, r->ceilings, r->measure, r->name);
        kept->failed = !r->measure.error.empty(), kept->summary = kept->failed ? "not counted: " + r->measure.error : roof_said(r->ceilings, r->measure);
        return [this, r] { roof_shown(r); };
    });
}

void CountersFeature::roof_shown(std::shared_ptr<Roof> r) {
    const u64 tab = roof_ ? roof_->doc : 0, gen = roof_ ? roof_->gen : 0;
    roof_ = r;
    r->gen = gen;
    panels_.open_page("Roofline numbers: " + r->name, roof_markdown(r->plan, r->ceilings, r->measure, r->name));
    if (r->charted) {
        r->doc = tab;
        if (!tab || !panels_.tab_open(tab))
            panels_.new_doc_behind([&](Doc& p) {
                p.title = "Roofline";
                p.read_only = true;
                r->doc = p.id;
                const std::string name = "roofline:" + std::to_string(p.id) + ":0";
                static const u8 kClear[4] = {0, 0, 0, 0};
                panels_.picture_made(name, kClear, 1, 1);
                p.image = panels_.picture_view(name);
            });
        layout_.tab_to_front(r->doc);
        paint();
    }
    if (!r->measure.error.empty()) status_.notify("Roofline: " + r->name + " was not counted: " + r->measure.error, 1);
    else status_.notify(r->name + ": " + roof_said(r->ceilings, r->measure));
}

void CountersFeature::paint() {
    if (!roof_ || !roof_->doc || !panels_.tab_open(roof_->doc)) return;
    const TabLooks lk = panels_.tab_looks();
    const std::shared_ptr<Roof> r = roof_;
    r->theme = lk.theme_gen;
    ChartLooks looks;
    looks.density = std::max(1.0f, lk.density);
    looks.size = lk.font->px() / looks.density * 0.85f;
    looks.font_path = lk.font->path(), looks.font_index = lk.font->index();
    md_ink_colours(*lk.colours, lk.theme->bg, looks.pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, looks.pal.bg);
    const int w = static_cast<int>(760 * looks.density), h = static_cast<int>(500 * looks.density);
    const u64 gen = ++r->gen;
    tasks_.job([this, r, looks, w, h, gen](std::stop_token stop) -> std::function<void()> {
        ChartFrame frame;
        auto rgba = std::make_shared<std::vector<u8>>();
        std::string why;
        const bool made = chart_picture(r->chart, looks, w, h, stop, &frame, rgba.get(), &why);
        // On the editor's own background, not a clear picture's squares (the chart's colours have their share of it taken already).
        for (size_t i = 0; i + 3 < rgba->size(); i += 4) {
            u8* const px = rgba->data() + i;
            for (size_t c = 0; c < 3; ++c) px[c] = static_cast<u8>(std::min(255.0f, static_cast<float>(px[c]) + looks.pal.bg[c] * static_cast<float>(255 - px[3])));
            px[3] = 255;
        }
        return [this, r, rgba, w, h, gen, made, why] {
            Doc* const d = r == roof_ && gen == r->gen ? docs_.find_doc(r->doc) : nullptr;
            if (!d) return;
            if (!made) return status_.notify("The roofline could not be drawn: " + why, 1);
            const std::string name = "roofline:" + std::to_string(r->doc) + ":" + std::to_string(gen) + "/" + r->name;
            panels_.picture_made(name, rgba->data(), w, h, true);
            if (d->image) {
                ImageTabs::repoint(*d->image, name);
                ImageTabs::footer(*d->image, r->name + ": " + roof_said(r->ceilings, r->measure), {{"+ - 0", "zoom"}});
            }
            status_.redraw();
        };
    });
}

void CountersFeature::sync() {
    if (roof_ && roof_->doc && panels_.tab_looks().theme_gen != roof_->theme) paint();
}

// ---------------------------------------------------------------- contended cache lines

void CountersFeature::contention_off() {
    status_.notify(speed_.contention_off() ? "The contended cache lines' marks are off" : "No contended cache line is marked");
}

void CountersFeature::contention() {
    MeasureRun run;
    if (!runs(&run)) return;
    const std::string before = run.host.empty() ? std::string() : remote_prefix(run.host);
    // A build may leave its folder out of its debug information (-ffile-prefix-map): its files are looked for from the program and from the project.
    std::string root = workspace_.build_root(), host, there;
    if (split_remote(root, &host, &there)) root = there;
    const std::vector<std::string> folders = {run.there.substr(0, run.there.rfind('/')), host == run.host ? root : std::string()};
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "contention", .name = "contended cache lines"});
    profile_.measure("Running " + run.name + " under perf c2c for the cache lines its threads contend for\xE2\x80\xA6", "looking for " + run.name + "'s contended cache lines", run, kept, [this, kept, run, before, folders](std::stop_token stop) -> std::function<void()> {
        std::string out;
        fs_run(run.dir, contend_script(run.command(), run.args), &out, kProgramMs, stop);
        const ContendRun got = contend_read(out);
        std::vector<ContendModule> modules;
        for (const std::string& path : contend_modules(got))
            if (!stop.stop_requested()) modules.push_back(module_read(path, before, stop));
        std::map<std::string, std::string> whole;  // (each file's path as the program has it: where it is)
        Contended c = contend_fields(got, modules, [&](const std::string& path) {
            std::string text;
            for (const std::string& folder : folders) {
                const std::string at = path_plain(before + (path.starts_with('/') ? path : folder + "/" + path));
                if (stop.stop_requested() || folder.empty() || !fs_read(at, &text, 8u << 20)) continue;
                whole[path] = at;
                return text;
            }
            return std::string();
        });
        const auto placed = [&](std::string& path) {
            if (path.empty()) return;
            if (const auto it = whole.find(path); it != whole.end()) path = it->second;
            else if (path.starts_with('/')) path = path_plain(before + path);
            else
                for (const std::string& folder : folders) {
                    const std::string at = path_plain(before + folder + "/" + path);
                    if (std::string text; folder.empty() || !fs_read(at, &text, 8u << 20)) continue;
                    path = at;
                    break;
                }
        };
        for (ContendField& f : c.fields) {
            placed(f.path);
            for (ContendWho& w : f.who) placed(w.path);
        }
        std::map<std::string, std::map<u32, std::string>> marks;
        size_t fields = 0;
        for (size_t i = 0; i < c.fields.size(); ++i) {
            const ContendField& f = c.fields[i];
            if (f.path.empty() || !f.at || !(f.waits || f.stores)) continue;
            std::string& at = marks[f.path][f.at];
            if (at.empty()) at = contend_words(c, i), ++fields;
        }
        const i64 made = run.host.empty() ? file_stamp(run.there) : 0;
        const bool debug = std::ranges::any_of(modules, [](const ContendModule& m) { return m.info != nullptr; });
        const std::string said = !got.error.empty() ? "Contended cache lines: " + (got.error == "perf is not installed" ? not_installed("perf", run.host) : got.error)
                                 : got.lines.empty() ? run.name + ": no cache line was seen going from one CPU's cache to another's"
                                                     : run.name + ": " + std::to_string(got.lines.size()) + (got.lines.size() == 1 ? " contended cache line, " : " contended cache lines, ") +
                                                           (fields ? std::to_string(fields) + (fields == 1 ? " field" : " fields") + " of its source on them" : debug ? "whose fields are not known" : "whose fields are not known: build it with -g");
        const std::string md = contend_markdown(got, c, run.name);
        kept->file = "contended lines.md", kept->text = kept->log = md;
        kept->failed = !got.error.empty(), kept->summary = kept->failed ? got.error : std::to_string(got.lines.size()) + (got.lines.size() == 1 ? " contended line" : " contended lines");
        return [this, name = run.name, bad = !got.error.empty(), said, made, here = run.host.empty(), marks = std::move(marks), md] {
            if (!bad) speed_.take_contention(here ? marks : std::map<std::string, std::map<u32, std::string>>(), made);
            panels_.open_page("Contended lines: " + name, md);
            status_.notify(said, bad ? 1 : 0);
        };
    });
}

// ---------------------------------------------------------------- memory nodes

void CountersFeature::places() {
    MeasureRun run;
    if (!profile_.measure_run(&run)) return;
#if !defined(__linux__)
    return status_.notify("Which memory node a page is on is Linux's to say: this machine has one memory for all its CPUs", 1);
#endif
    if (!run.host.empty()) return status_.notify("Allocations are followed in a program on this machine only", 1);
    std::string err;
    const std::string library = alloc_library(&err);
    if (library.empty()) return status_.notify("Memory nodes: " + err, 1);
    const auto kept = std::make_shared<MeasureKept>(MeasureKept{.maker = "places", .name = "memory nodes"});
    profile_.measure("Running " + run.name + " for which memory node each allocation lands on\xE2\x80\xA6", "following " + run.name + "'s allocations", run, kept, [this, kept, run, library](std::stop_token stop) -> std::function<void()> {
        std::string out, missing;
        fs_run(run.dir, mem_place_script(library, sh_word(run.there), run.args, run.env, kPlaceMs), &out, kProgramMs, stop);
        const MemPlaces m = mem_places(out, addresses_named(mem_place_log(out), &missing));
        std::string md = mem_place_markdown(m, run.name);
        if (!missing.empty() && m.error.empty()) md += "\n" + missing + ", so no function names or source lines but those the program exports.\n";
        kept->file = "memory nodes.md", kept->text = kept->log = md, kept->summary = mem_place_said(m), kept->failed = !m.error.empty();
        return [this, name = run.name, bad = !m.error.empty(), said = mem_place_said(m), md] {
            panels_.open_page("Memory nodes: " + name, md);
            status_.notify(name + ": " + said, bad ? 1 : 0);
        };
    });
}

}  // namespace blit
