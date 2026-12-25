// Vitis HLS (hls.hpp): the project's C simulation, synthesis and C/RTL
// co-simulation run in the output terminal, and what synthesis and
// co-simulation reported (each loop's latency, II, trip count and
// resources; the RTL's latency) shown in the Docs tab. The schedule of the
// newest run, Vitis HLS's or another tool's (hlsschedule.hpp), as a diagram.
#include <algorithm>
#include <filesystem>
#include <map>

#include "apphls.hpp"
#include "diagrampage.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "hls.hpp"
#include "hlsschedule.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

// The project in the folder, and where its steps run (hls_place).
bool hls_project(const std::string& root, HlsProject* p, std::string* place) {
    std::vector<std::string> files = files_under(root, {".cfg", ".app", ".aps"}, 5, 400);
    for (std::string& f : files) f = f.substr(root.size() + 1);
    const auto read = [&](const std::string& rel) {
        std::string text;
        fs_read(root + "/" + rel, &text, 1u << 20);
        return text;
    };
    if (!hls_find(files, read, p)) return false;
    *place = hls_place(root, p);
    return true;
}

// The tools' folders where AMD installs them, put on the PATH when it has
// not got them: vitis-run, v++ and vitis_hls sit beside the Vivado blit
// finds in /tools/Xilinx, but a shell over ssh has no settings64.sh
// sourced, and "vitis-run is not installed" was said of a machine that had
// it. (FOLDER/VERSION/Vitis/bin from 2025.1; FOLDER/Vitis/VERSION/bin and
// Vitis_HLS before.) Run where the step runs, here or on another machine,
// by the user's login shell: the folders looked through by sh, as zsh
// stops at a pattern that matches nothing ("no matches found").
constexpr const char* kXilinxPath =
    "x=$(/bin/sh -c 'for d in /tools/Xilinx/*/Vitis/bin /tools/Xilinx/Vitis/*/bin /tools/Xilinx/Vitis_HLS/*/bin /opt/Xilinx/*/Vitis/bin /opt/Xilinx/Vitis/*/bin "
    "/opt/Xilinx/Vitis_HLS/*/bin \"$HOME\"/Xilinx/*/Vitis/bin \"$HOME\"/Xilinx/Vitis/*/bin; do [ -d \"$d\" ] && x=\"$d\"; done; echo \"$x\"'); "
    "if [ -n \"$x\" ] && ! command -v vitis-run >/dev/null 2>&1 && ! command -v vitis_hls >/dev/null 2>&1; then PATH=\"$x:$PATH\"; export PATH; fi; ";

// The newest file under `dir` whose name ends with `end`.
std::string newest(const std::string& dir, std::string_view end) {
    std::string best;
    std::filesystem::file_time_type when{};
    const std::vector<std::string> found = files_under(dir, {end}, 6, 200);
    for (const std::string& f : found) {
        std::error_code ec;
        const auto t = std::filesystem::last_write_time(f, ec);
        if (!ec && (best.empty() || t > when)) best = f, when = t;
    }
    // (Another machine's: no time read here, the first found. Its report
    // was "not there yet" after a synthesis over ssh.)
    if (best.empty() && !found.empty()) best = found.front();
    return best;
}

std::filesystem::file_time_type written(const std::string& f) {
    std::error_code ec;
    const auto t = std::filesystem::last_write_time(f, ec);
    return ec ? std::filesystem::file_time_type::min() : t;
}

// Files under a folder with one of a tool's endings.
std::vector<std::string> ending(const std::string& dir, const std::vector<std::string_view>& ends, int depth, size_t most) {
    std::vector<std::string> out;
    for (const std::string_view e : ends) {
        std::vector<std::string> f = files_under(dir, {e}, depth, most);
        out.insert(out.end(), std::make_move_iterator(f.begin()), std::make_move_iterator(f.end()));
    }
    return out;
}

// The newest run's schedule in a project, whichever tool made it.
bool read_schedule(const std::string& root, HlsSchedule* out, std::string* why, const std::stop_token& stop) {
    const HlsScheduleTool* tool = nullptr;
    std::string mark;
    for (const HlsScheduleTool& t : hls_schedule_tools())
        for (const std::string& f : files_under(root, {t.mark}, 8, 400))
            if (f.rfind(t.cut) != std::string::npos && (!tool || written(f) > written(mark))) tool = &t, mark = f;
    if (!tool) {
        *why = "No HLS schedule here yet:";
        for (const HlsScheduleTool& t : hls_schedule_tools()) *why += (t.name == hls_schedule_tools().front().name ? " " : "; ") + std::string(t.name) + ": " + std::string(t.how);
        return false;
    }
    std::vector<HlsFile> files, sources;
    const std::string run = mark.substr(0, mark.rfind(tool->cut));
    const auto take = [&](const std::string& path, u64 most) {
        HlsFile f{path, {}};
        return fs_read(path, &f.text, most) ? f : HlsFile{};
    };
    for (const std::string& f : ending(run + std::string(tool->folder), tool->ends, tool->depth, 600)) {
        if (stop.stop_requested()) return false;
        if (HlsFile h = take(f, 64u << 20); !h.path.empty()) files.push_back(std::move(h));
    }
    // What else it reads: of each ending, the newest that is it (the run's
    // own folder's before another's).
    for (const std::string_view e : tool->more) {
        bool any = false;
        for (const std::string& in : {run, root}) {
            std::vector<std::string> found = files_under(in, {e}, 6, 400);
            std::ranges::stable_sort(found, [&](const std::string& a, const std::string& b) { return written(a) > written(b); });
            for (size_t k = 0; k < std::min<size_t>(found.size(), 20) && !any && !stop.stop_requested(); ++k)
                if (HlsFile h = take(found[k], 64u << 20); !h.path.empty() && tool->is_more(h)) files.push_back(std::move(h)), any = true;
        }
    }
    const std::vector<std::string> code = files_under(root, {".c", ".cc", ".cpp", ".cxx", ".h", ".hh", ".hpp"}, 8, 2000);
    for (size_t k = 0; k < code.size() && !stop.stop_requested(); ++k)
        if (code[k].find("/HLS_output/") == std::string::npos)
            if (HlsFile h = take(code[k], 2u << 20); !h.path.empty()) sources.push_back(std::move(h));
    if (!tool->read(files, sources, out, why)) return false;
    // The tool's name of a source: the file in the project it ends as.
    std::map<std::string, std::string> known;
    const auto find = [&](std::string* f) {
        if (f->empty()) return;
        const auto [it, fresh] = known.try_emplace(*f, *f);
        if (fresh && !(f->starts_with('/') && fs_kind(*f) == 1)) {
            std::string end = *f;
            while (end.starts_with("../") || end.starts_with("./")) end = end.substr(end.find('/') + 1);
            size_t most = 0;  // (as many of its folders as are the same)
            for (const std::string& c : code) {
                if (path_base(c) != path_base(end)) continue;
                size_t same = 0;
                while (same < c.size() && same < end.size() && c[c.size() - 1 - same] == end[end.size() - 1 - same]) ++same;
                if (same > most) most = same, it->second = c;
            }
        }
        *f = it->second;
    };
    for (HlsFunction& f : out->functions) {
        for (HlsOp& o : f.ops) find(&o.file);
        for (HlsLoop& l : f.loops) {
            find(&l.file);
            for (HlsLimit& w : l.limits) find(&w.file);
        }
    }
    return true;
}

}  // namespace

// "Show the HLS schedule".
void HlsFeature::schedule() {
    const std::string* const root = workspace_.open_folder();
    if (!root) return status_.notify("Open a folder first", 1);
    if (reading_) return;
    std::string file;
    u32 line = 0;
    if (const Doc* const d = docs_.front_doc(); d && !d->diagram && !d->ed.path.empty()) file = d->ed.path, line = static_cast<u32>(d->ed.buf.line_of(d->ed.cursor()) + 1);
    reading_ = true;
    tasks_.job([this, root = *root, file, line](std::stop_token stop) -> std::function<void()> {
        HlsSchedule s;
        std::string why;
        if (!read_schedule(root, &s, &why, stop)) return [this, why] { reading_ = false, status_.notify(why.empty() ? "The HLS schedule was not read" : why, 1); };
        return [this, page = hls_schedule_page(s, file, line)] {
            reading_ = false;
            panels_.open_diagram(page);
        };
    });
}

void HlsFeature::step(int which) {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open a folder first", 1);
    if (reading_) return;
    reading_ = true;
    tasks_.job([this, root = *root, step = static_cast<HlsStep>(which)](std::stop_token) -> std::function<void()> {
        HlsProject p;
        std::string dir;
        const bool any = hls_project(root, &p, &dir);
        return [this, dir, step, any, p] {
            reading_ = false;
            if (!any) return status_.notify("No Vitis HLS project here: an hls_config.cfg (v++ --mode hls), or a project's hls.app", 1);
            const char* title = step == HlsStep::kCsim ? "HLS: C simulation" : step == HlsStep::kSynth ? "HLS: synthesis" : "HLS: C/RTL co-simulation";
            tasks_.run_command(dir, kXilinxPath + hls_command(p, step), title, [this, dir, p, step, title](int status) {
                if (status != 0) return status_.notify(std::string(title) + " failed (exit " + std::to_string(status) + ")", 1);
                if (step == HlsStep::kCsim) return status_.notify("C simulation passed", 0);
                show_in(dir + "/" + hls_report_dir(p), false);
            });
        };
    });
}

// "Show the HLS report": the project's last synthesis (and co-simulation).
void HlsFeature::show() {
    const std::string* root = workspace_.open_folder();
    if (!root) return status_.notify("Open a folder first", 1);
    if (!reading_) show_in(*root, true);
}

// The newest report under a folder shown (`find`: in the folder of the project
// found under it, if there is one), found and read on a worker.
void HlsFeature::show_in(const std::string& in, bool find) {
    reading_ = true;
    tasks_.job([this, in, find](std::stop_token) -> std::function<void()> {
        const auto said = [this](std::string why) { return [this, why] { reading_ = false, status_.notify(why, 1); }; };
        std::string dir = in;
        std::string place;
        if (HlsProject p; find && hls_project(in, &p, &place)) dir = place + "/" + hls_report_dir(p);
        const std::string syn = newest(dir, "csynth.rpt");
        if (syn.empty()) return said("No HLS synthesis report (csynth.rpt) yet: run HLS synthesis");
        std::string text, why;
        if (!fs_read(syn, &text)) return said("Cannot read " + syn);
        HlsReport r;
        if (!hls_read_csynth(text, &r, &why)) return said(why);
        // (The co-simulation's report, from the same solution: beside syn/, in sim/.)
        const std::string sol = syn.substr(0, syn.rfind("/syn/") == std::string::npos ? 0 : syn.rfind("/syn/"));
        if (!sol.empty()) {
            const std::string cos = newest(sol + "/sim", "_cosim.rpt");
            if (!cos.empty() && fs_read(cos, &text)) hls_read_cosim(text, &r);
        }
        return [this, title = "HLS: " + r.top, page = hls_markdown(r)] {
            reading_ = false;
            panels_.open_page(title, page);
        };
    });
}

// "Point clangd at Vitis HLS's headers": a .clangd for the project in its
// folder (kHlsClangd), where it has none; one there already is not written
// over, and what to add to it is said.
void HlsFeature::clangd() {
    const std::string* rootp = workspace_.open_folder();
    if (!rootp) return status_.notify("Open the HLS project's folder first", 1);
    if (reading_) return;
    reading_ = true;
    tasks_.job([this, root = *rootp](std::stop_token) -> std::function<void()> {
        const auto said = [this](std::string why) { return [this, why] { reading_ = false, status_.notify(why, 1); }; };
        if (fs_kind(root + "/.clangd") != 0) return said("The project has a .clangd already: add -I<Vitis>/include (where ap_int.h is) to its CompileFlags' Add");
        std::string out;
        fs_run(root, kHlsClangd, &out, 20000);
        if (fs_kind(root + "/.clangd") == 0) return said("No .clangd written" + (out.empty() ? std::string() : ": " + out.substr(0, out.find('\n'))));
        if (out.find("no Vitis include") != std::string::npos) return said("Wrote .clangd, but found no Vitis include folder (ap_int.h): add -I<Vitis>/include to it");
        return [this] {
            reading_ = false;
            status_.notify("Wrote .clangd: clangd reads ap_int.h and the HLS types from Vitis's include folder");
            code_.restart_servers();
        };
    });
}

}  // namespace blit
