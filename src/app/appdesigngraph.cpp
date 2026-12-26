// What an HDL build reads, and what its constraints cover, each drawn in a
// diagram tab. The files are read and linked on a worker, as they are in
// their tabs where they are open, and again as one of them is saved while
// the tab is open; what is wrong is in the Problems tab too.
#include "appdesigngraph.hpp"

#include <algorithm>
#include <cstdlib>
#include <set>
#include <utility>

#include "buildscan.hpp"
#include "cdcsource.hpp"
#include "constraints.hpp"
#include "doc.hpp"
#include "filelist.hpp"
#include "fsio.hpp"
#include "hdlindex.hpp"
#include "pins.hpp"
#include "remote.hpp"
#include "rtlmodel.hpp"
#include "simrun.hpp"
#include "srcgraph.hpp"

namespace blit {

namespace {

constexpr u64 kMostText = 16u << 20;
constexpr size_t kMostScripts = 32;

using TextMap = std::map<std::string, std::string>;

SrcIo files_io(std::shared_ptr<const TextMap> open) {
    SrcIo io;
    io.read = [open](const std::string& p, std::string* t) {
        if (const auto it = open->find(p); it != open->end()) return *t = it->second, true;
        return fs_read(p, t, kMostText);
    };
    io.kind = [](const std::string& p) { return fs_kind(p); };
    io.names = [](const std::string& dir) {
        std::vector<std::string> names;
        for (const FsEntry& e : fs_list(dir))
            if (!e.dir) names.push_back(e.name);
        return names;
    };
    io.env = [](const std::string& n) {
        const char* v = std::getenv(n.c_str());
        return std::string(v ? v : "");
    };
    return io;
}

// The files under a folder that `want` takes, wherever it is, by path.
std::vector<std::string> found_under(const std::string& root, bool (*want)(std::string_view), std::initializer_list<std::string_view> names) {
    std::vector<SimDump> found;
    if (is_remote(root)) {
        std::string out;
        if (fs_run(root, files_written_command(-1, names), &out, 20'000)) found = sim_find_read(out, -1);
    } else {
        found = files_written_here(root, 0, want);
    }
    std::vector<std::string> out;
    for (const SimDump& f : found) out.push_back(root + "/" + f.path);
    // (The nearest the top first: the project's own before a core's.)
    std::ranges::sort(out, {}, [](const std::string& p) { return std::pair(std::ranges::count(p, '/'), p); });
    return out;
}

// The project's build script: the first under its folder that reads sources.
SrcPlan plan_found(const std::string& root, const SrcIo& io) {
    size_t tried = 0;
    for (const std::string& f : found_under(root, src_script_name, {"*.tcl", "*.ys", "*.qsf"})) {
        if (tried++ == kMostScripts) break;
        std::string text;
        if (!io.read(f, &text)) continue;
        if (SrcPlan p = src_plan_script(f, text, io); !p.reads.empty()) return p;
    }
    return {};
}

BuildProblem problem_of(const std::string& file, u32 line, u32 col, bool warning, const std::string& message, const char* code) {
    BuildProblem b;
    b.path = file, b.line = std::max(1u, line), b.col = std::max(1u, col), b.severity = warning ? 2 : 1, b.message = message, b.code = code;
    return b;
}

}  // namespace

// The texts of the open tabs, by path.
DesignGraphFeature::Texts DesignGraphFeature::open_texts() {
    auto out = std::make_shared<TextMap>();
    for (Doc* d : docs_.open_docs()) {
        const std::string& p = d->ed.path;
        if (d->loading || p.empty()) continue;
        if (hdl_source_name(p) || constraint_file(p) || src_script_name(p) || p.ends_with(".f") || p.ends_with(".vh") || p.ends_with(".svh") || p.ends_with(".h") || p.ends_with(".inc"))
            (*out)[full_path(p)] = d->ed.buf.text(0, d->ed.buf.size());
    }
    return out;
}

std::string DesignGraphFeature::front_path() {
    const Doc* d = docs_.front_doc();
    return d && !d->ed.path.empty() ? full_path(d->ed.path) : std::string();
}

// `make` on a worker (one that reads other machines' files, for a folder on
// one), and what it made shown: in a new tab, or (`again`) in the one there is.
void DesignGraphFeature::work(Shown* to, bool again, std::function<Made()> make) {
    const u32 asked = ++to->asked;
    ++busy_;
    auto run = [this, to, again, asked, make = std::move(make)](std::stop_token) -> std::function<void()> {
        auto made = std::make_shared<Made>(make());
        return [this, to, again, asked, made] {
            --busy_;
            if (asked != to->asked) return;
            if (!made->why.empty()) {
                if (!again) status_.notify(made->why, 1);
                return;
            }
            if (to->problems) build_.forget_problems(to->problems);  // (none found now is none, not the last ones)
            panels_.problems(&to->problems, made->title, std::move(made->problems));
            if (!again) to->tab = panels_.open_diagram(std::move(made->page));
            else if (panels_.tab_open(to->tab)) panels_.diagram_again(to->tab, std::move(made->page));
            status_.redraw();
        };
    };
    const std::string* root = workspace_.open_folder();
    if (!tasks_.job_at(root && is_remote(*root), std::move(run))) --busy_, status_.notify("This blit is built without other machines", 1);
}

// "Show what the build reads": the file list or build script in front, else
// the project's list, else its build script, else the sources blit finds.
void DesignGraphFeature::sources() {
    if (hdl_tools_.hdl_wait_far([this] { sources(); })) return;
    const std::string front = front_path();
    sources_.script = front.ends_with(".f") || front.ends_with("/verible.filelist") || src_script_name(front) ? front : std::string();
    make_sources(false);
}

void DesignGraphFeature::make_sources(bool again) {
    const std::string* open = workspace_.open_folder();
    const std::string front = front_path(), root = open ? *open : front.substr(0, front.rfind('/'));
    if (root.empty()) {
        if (!again) status_.notify("Open a folder first", 1);
        return;
    }
    std::string list;
    std::shared_ptr<const FileList> fl;
    if (sources_.script.empty() && open) fl = hdl_tools_.hdl_project_list(&list);
    std::vector<std::string> files;
    if (const auto ix = !fl ? hdl_tools_.hdl_index_now() : nullptr) {
        std::set<std::string> all;
        for (const auto& [name, m] : ix->modules) all.insert(m.at.file);
        files.assign(all.begin(), all.end());
    }
    work(&sources_, again, [root, front, fl, list, files = std::move(files), script = sources_.script, open_text = open_texts()] {
        Made m;
        const SrcIo io = files_io(open_text);
        SrcPlan plan;
        if (script.ends_with(".f") || script.ends_with(".filelist")) {
            FileListIo fio{io.read, [&](const std::string& p, bool dir) { return io.kind(p) == (dir ? 2 : 1); }, io.env};
            plan = src_plan_list(filelist_read(script, fio), script, script.substr(0, script.rfind('/')));
        } else if (!script.empty()) {
            if (std::string text; io.read(script, &text)) plan = src_plan_script(script, text, io);
        }
        if (plan.reads.empty() && fl) {
            const std::string said = !fl->lists.empty() ? fl->lists[0] : list;
            plan = src_plan_list(*fl, said, fl->lists.size() == 1 || said.empty() ? root : said.substr(0, said.rfind('/')));
        }
        if (plan.reads.empty()) plan = plan_found(root, io);
        if (plan.reads.empty()) plan = src_plan_files(files);
        if (plan.reads.empty()) {
            m.why = "No HDL sources found: no file list (files.f), and no build script that reads any";
            return m;
        }
        const SrcGraph g = src_graph(plan, io);
        m.page = src_graph_page(plan, g, root, front);
        m.title = "Sources" + (plan.name.empty() ? std::string() : ": " + plan.name);
        for (const SrcProblem& p : g.problems) m.problems.push_back(problem_of(p.file, p.line, p.col, p.warning, p.message, "sources"));
        return m;
    });
}

// "Show what the constraints cover"
void DesignGraphFeature::constraints() {
    if (hdl_tools_.hdl_wait_far([this] { constraints(); })) return;
    make_constraints(false);
}

void DesignGraphFeature::make_constraints(bool again) {
    const std::string* open = workspace_.open_folder();
    const std::shared_ptr<const HdlIndex> ix = open ? hdl_tools_.hdl_index_now() : nullptr;
    if (!ix || ix->modules.empty()) {
        if (!again) status_.notify(open ? "No HDL sources found: no file list (files.f) in the working folder" : "Open a folder first", 1);
        return;
    }
    const std::shared_ptr<const FileList> fl = hdl_tools_.hdl_project_list();
    // The cursor's line of a constraint file, or the name at it in a source: chosen.
    const std::string front = front_path();
    u32 line = 0;
    std::string name;
    if (const Doc* d = docs_.front_doc(); d && !front.empty()) {
        const Buffer& b = d->ed.buf;
        const u64 at = std::min<u64>(d->ed.cursor(), b.size()), row = b.line_of(at), start = b.line_start(row);
        line = static_cast<u32>(row) + 1;
        const std::string text = b.text(start, std::min<u64>(d->ed.line_end(row) - start, 4000));
        auto word = [&](size_t k) { return k < text.size() && (std::isalnum(static_cast<unsigned char>(text[k])) || text[k] == '_'); };
        size_t from = static_cast<size_t>(at - start), to = from;
        while (from > 0 && word(from - 1)) --from;
        while (word(to)) ++to;
        if (hdl_source_name(front)) name = text.substr(std::min(from, text.size()), to - from);
    }
    // (Another machine's sources: as its design was last read, on this thread.)
    auto texts = std::make_shared<TextMap>(*open_texts());
    std::set<std::string> files;
    for (const auto& [n, m] : ix->modules)
        if (!m.at.file.empty()) files.insert(m.at.file);
    if (fl) files.insert(fl->files.begin(), fl->files.end());  // (an architecture alone, a package)
    if (is_remote(*open))
        for (const std::string& f : files)
            if (std::string t; !texts->contains(f) && hdl_tools_.hdl_text(f, &t)) (*texts)[f] = std::move(t);
    work(&constraints_, again, [root = *open, ix, top = fl ? fl->top : std::string(), front, line, name, files = std::move(files), texts] {
        Made m;
        const SrcIo io = files_io(texts);
        // The files the build script reads, where there is one that reads any; else all under the folder.
        std::vector<std::string> from;
        for (const SrcRead& r : plan_found(root, io).reads)
            if (r.kind == SrcRead::kConstraint && r.there && constraint_file(r.path)) from.push_back(r.path);
        if (from.empty() || (constraint_file(front) && std::ranges::find(from, front) == from.end()))
            from = pins_project_files(found_under(root, constraint_file, {"*.xdc", "*.sdc", "*.pdc", "*.fdc", "*.ldc", "*.lpf", "*.pcf", "*.cst", "*.qsf"}), found_under(root, pins_core_file, {"*.xci"}));
        Constraints c;
        for (const std::string& f : from)
            if (std::string text; io.read(f, &text)) constraints_read(f, text, &c);
        if (from.empty()) {
            m.why = "No constraint file found under the working folder (.xdc, .sdc, .lpf, .pdc, .pcf...)";
            return m;
        }
        std::vector<CdcSourceFile> sources;
        for (const std::string& f : files) {
            std::string text;
            if (hdl_source_name(f) && io.read(f, &text)) sources.push_back({f, std::make_shared<const RtlFile>(vhdl_source_name(f) ? rtl_read_vhdl(text, ix.get()) : rtl_read_verilog(text))});
        }
        const std::string of = constraint_top(*ix, c, top);
        if (of.empty()) {
            m.why = "No module with ports is the design's top";
            return m;
        }
        const ConLinks l = constraint_links(*ix, of, cdc_clocks(*ix, sources, of), c);
        m.page = constraint_page(l, c, root, constraint_file(front) ? front : std::string(), line, name);
        m.title = "Constraints: " + of;
        for (const ConProblem& p : l.problems) m.problems.push_back(problem_of(p.file, p.line, p.col, true, p.message, "constraints"));
        return m;
    });
}

void DesignGraphFeature::saved(const std::string& path) {
    const bool source = hdl_source_name(path) || path.ends_with(".vh") || path.ends_with(".svh") || path.ends_with(".h") || path.ends_with(".inc");
    const bool script = path.ends_with(".f") || path.ends_with("/verible.filelist") || src_script_name(path);
    for (Shown* s : {&sources_, &constraints_}) {
        if (!s->tab || !(source || script || constraint_file(path))) continue;
        if (!panels_.tab_open(s->tab)) {  // (closed: its problems go with it)
            if (s->problems) build_.forget_problems(s->problems);
            s->tab = 0;
        } else if (s == &sources_) {
            make_sources(true);
        } else {
            make_constraints(true);
        }
    }
}

}  // namespace blit
