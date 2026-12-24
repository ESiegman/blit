// The project's shape (archmodel.hpp reads it): what changes with the file
// in front (a quiet line in the status bar), the pairs of files that change
// together with no link between them, the folders' dependency structure
// matrix, the code checked against a sketch of its architecture (a
// reflexion model), the hotspot map (lines as area, commits as heat), and
// Markdown's code references that no longer resolve, with decision
// records (docs/adr) and the code that cites them. Each a Markdown report
// in the project's state folder, shown in the preview; its links to a line
// open it, and its blit-arch: links list what is behind a cell or an edge.
#include <algorithm>
#include <chrono>
#include <cmath>
#include <map>
#include <memory>
#include <set>

#include "apparch.hpp"
#include "diagrampage.hpp"
#include "doc.hpp"
#include "frame.hpp"
#include "remote.hpp"
#include "builds.hpp"
#include "strutil.hpp"
#include "git.hpp"
#include "archmodel.hpp"
#include "archpages.hpp"
#include "buildscan.hpp"
#include "diagram.hpp"
#include "fsio.hpp"
#include "picturestore.hpp"
#include "sizemap.hpp"
#include "imagetabs.hpp"
#include "wake.hpp"

namespace blit {

void md_ink_colours(const ThemeColors& tc, const float* bg, float (*ink)[3]);  // (appmarkdown.cpp)

struct ArchFeature::ArchUi {
    // The history, as git log said it (read on a worker, again once git's state changes and a minute has gone by).
    std::string root;
    u64 read_gen = 0;
    i64 read_at = 0;
    bool reading = false;
    bool files_reading = false;  // (read_files: one at a time)
    std::vector<std::vector<std::string>> commits;
    std::map<std::string, std::string> notes;  // a file (relative to root) to its status line
    std::vector<std::function<void()>> after;  // (what waits for the reading)
    // What a report's blit-arch: links name.
    std::vector<std::vector<ArchDep>> cells;  // (the matrix's, r * n + c)
    std::map<std::string, std::vector<ArchDep>> edges;  // (the reflexion's divergent edges, "A>B")
    u64 arch_problems = 0, doc_problems = 0;
    u64 pic_doc = 0;
    std::string picture;
    u64 gen = 0;
};

ArchFeature::ArchUi& ArchFeature::ui() {
    if (!arch_) arch_ = std::make_shared<ArchUi>();
    return *arch_;
}

namespace {

std::string leaf_of(const std::string& p) { return std::string(path_base(p)); }

constexpr const char* kReadingFiles = "Reading the project's files\xE2\x80\xA6";

i64 arch_now() { return static_cast<i64>(std::chrono::duration_cast<std::chrono::seconds>(std::chrono::system_clock::now().time_since_epoch()).count()); }

}  // namespace

// The project's history: once, and again after git's state changed (at most a minute apart).
void ArchFeature::history(std::function<void()> then) {
    ArchUi& u = ui();
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return;
    const i64 now = arch_now();
    const bool fresh = u.root == *root && (u.read_gen == repo_.git_gen() || now - u.read_at < 60);
    if (fresh && !u.reading) {
        if (then) then();
        return;
    }
    if (then) u.after.push_back(std::move(then));
    if (u.reading) return;
    u.reading = true;
    const std::string r = *root;
    const u64 gen = repo_.git_gen();
    tasks_.job([this, r, gen](std::stop_token) -> std::function<void()> {
        std::string out;
        const bool ok = fs_run(r, git_guard_sh(r) + "git log --relative --no-merges --name-only --format=@@%H -n 3000", &out, 30'000);
        auto commits = std::make_shared<std::vector<std::vector<std::string>>>(ok ? arch_commits(out) : std::vector<std::vector<std::string>>{});
        return [this, r, gen, commits] {
            ArchUi& a = ui();
            a.reading = false;
            a.root = r, a.read_gen = gen, a.read_at = arch_now();
            a.commits = std::move(*commits);
            a.notes.clear();
            ++gen_;
            status_.redraw();
            std::vector<std::function<void()>> after;
            after.swap(a.after);
            for (auto& f : after) f();
        };
    });
}

void ArchFeature::read_files(const std::string& root, std::function<std::function<void()>(std::vector<ArchFile> files)> work, bool every_language) {
    ArchUi& u = ui();
    if (u.files_reading) return status_.notify("The project's files are being read already");
    u.files_reading = true;
    status_.notify(kReadingFiles);
    tasks_.job([this, root, work = std::move(work), every_language](std::stop_token stop) -> std::function<void()> {
        std::vector<ArchFile> files = arch_files(root, 20000, every_language, [stop](const std::string&) { return stop.stop_requested(); });
        std::function<void()> show = work(std::move(files));
        return [this, root, show = std::move(show)] {
            ui().files_reading = false;
            status_.unnotify(kReadingFiles);
            if (const std::string* now = workspace_.open_folder(); now && *now == root) show();
        };
    });
}

std::string ArchFeature::note(const std::string& path) {
    if (!workspace_.config().git || path.empty() || is_remote(path)) return {};
    const std::string* root = workspace_.open_folder();
    if (!root || !path.starts_with(*root + "/")) return {};
    ArchUi& u = ui();
    if (u.root != *root || (u.read_gen != repo_.git_gen() && arch_now() - u.read_at >= 60)) history(nullptr);
    if (u.root != *root) return {};
    const std::string rel = path.substr(root->size() + 1);
    if (const auto it = u.notes.find(rel); it != u.notes.end()) return it->second;
    std::string note;
    const std::vector<ArchCoupling> cs = arch_coupled(u.commits, rel);
    for (size_t k = 0; k < cs.size() && k < 2; ++k)
        note += (k ? ", " : "usually changes with ") + leaf_of(cs[k].other) + (k ? "" : " (" + std::to_string(cs[k].together) + " of " + std::to_string(cs[k].of) + " commits)");
    u.notes[rel] = note;
    return note;
}

// Writes a report and shows it in the preview.
void ArchFeature::report(const std::string& name, const std::string& text) {
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    const std::string dir = project_state(*root, "arch");
    std::string err;
    if (!fs_mkdirs(dir, &err)) return status_.notify("Could not make " + dir + ": " + err, 1);
    const std::string path = dir + "/" + name + ".md";
    if (!fs_write(path, text, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    if (!panels_.open_report(path, nullptr)) return;
}

void ArchFeature::coupling_show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Change coupling: a project folder on this machine, in git", 1);
    status_.notify("Reading the history\xE2\x80\xA6");
    history([this] {
        ArchUi& u = ui();
        const std::string top = u.root;
        if (u.commits.empty()) return status_.notify("No history: not a git repository, or no commits", 1);
        read_files(top, [this, top, commits = u.commits](const std::vector<ArchFile>& files) -> std::function<void()> {
            const std::vector<ArchPair> pairs = arch_pairs(commits);
            std::set<std::pair<std::string, std::string>> linked;
            for (const ArchDep& d : arch_deps(files)) linked.insert({std::min(d.from, d.to), std::max(d.from, d.to)});
            std::string md = "# Files that change together\n\nFrom the last " + std::to_string(commits.size()) +
                             " commits (`git log`). A pair changed together in at least three commits, and in at least a third of the commits of the one that changes less.\n\n";
            std::string hidden, seen;
            u32 nh = 0, ns = 0;
            for (const ArchPair& p : pairs) {
                const bool link = linked.contains({p.a, p.b});
                const std::string row = "| [" + arch_md(p.a) + "](" + top + "/" + p.a + ") | [" + arch_md(p.b) + "](" + top + "/" + p.b + ") | " + std::to_string(p.together) +
                                        " | " + std::to_string(p.of_a) + " | " + std::to_string(p.of_b) + " |\n";
                if (link) seen += row, ++ns;
                else hidden += row, ++nh;
                if (nh + ns >= 400) break;
            }
            const std::string head = "| file | file | together | commits of the first | of the second |\n|---|---|---|---|---|\n";
            md += "## With no link between them\n\nNo #include, import, call or instance joins these: the coupling only the history shows (a header and the RTL behind its registers, a model and its port).\n\n";
            md += nh ? head + hidden : std::string("None.\n");
            md += "\n## With a link\n\n";
            md += ns ? head + seen : std::string("None.\n");
            return [this, md, nh] {
                report("coupling", md);
                status_.notify(std::to_string(nh) + (nh == 1 ? " pair changes" : " pairs change") + " together with no link between them");
            };
        });
    });
}

void ArchFeature::dsm_show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("The dependency matrix: a project folder on this machine", 1);
    read_files(*root, [this](const std::vector<ArchFile>& files) -> std::function<void()> {
        const std::vector<ArchDep> deps = arch_deps(files);
        if (deps.empty()) return [this] { status_.notify("No file of the project depends on another (no #include, import, call or instance between them)", 1); };
        std::vector<std::string> paths;
        for (const ArchFile& f : files) paths.push_back(f.path);
        const int depth = arch_depth(paths);
        const ArchDsm m = arch_dsm(deps, depth);
        const size_t n = m.names.size();
        std::string md = "# Dependency structure matrix\n\nEach row's dependencies on each column (#includes, imports, calls, instances), by folder. In this order what is depended on comes before what depends on it, "
                         "so dependencies fall below the diagonal; one above it is part of a cycle (marked \xE2\x86\xBB). Each number links to the dependencies behind it.\n\n|   | module |";
        for (size_t c = 0; c < n; ++c) md += " " + std::to_string(c + 1) + " |";
        md += "\n|---|---|";
        for (size_t c = 0; c < n; ++c) md += "---|";
        md += "\n";
        u32 above = 0;
        for (size_t r = 0; r < n; ++r) {
            md += "| " + std::to_string(r + 1) + " | " + (m.cycle[r] >= 0 ? "**" + arch_md(m.names[r]) + "** \xE2\x86\xBB" : arch_md(m.names[r])) + " |";
            for (size_t c = 0; c < n; ++c) {
                if (r == c) md += " \xE2\x96\xA0 |";
                else if (m.cells[r][c]) {
                    md += " [" + std::to_string(m.cells[r][c]) + "](blit-arch:dsm:" + std::to_string(r * n + c) + ")" + (c > r ? " \xE2\x86\xBB" : "") + " |";
                    above += c > r;
                } else md += "   |";
            }
            md += "\n";
        }
        md += "\n" + std::to_string(n) + " modules, " + std::to_string(deps.size()) + " dependencies between files" + (above ? ", " + std::to_string(above) + " above the diagonal (in a cycle)" : ", no cycles") + ".\n";
        return [this, md, cells = m.why] {
            ui().cells = cells;
            report("matrix", md);
        };
    });
}

void ArchFeature::reflexion_show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Checking the architecture: a project folder on this machine", 1);
    std::string sketch_path, text;
    for (const char* c : {"docs/architecture.md", "docs/ARCHITECTURE.md", "ARCHITECTURE.md", "architecture.md", ".blit/architecture.md"})
        if (fs_read(*root + "/" + c, &text)) {
            sketch_path = *root + "/" + c;
            break;
        }
    if (sketch_path.empty()) {
        // (none: one to start from, its boxes the top folders)
        return read_files(*root, [this, root = *root](const std::vector<ArchFile>& files) -> std::function<void()> {
            std::set<std::string> mods;
            for (const ArchFile& f : files) mods.insert(arch_module(f.path, 1));
            std::string md = "# Architecture\n\nThe parts of the project and the dependencies allowed between them. \"Check the architecture against its sketch\" marks where the code differs.\n\n```mermaid\nflowchart TD\n";
            std::string map;
            for (const std::string& m : mods) {
                std::string id;
                for (const char ch : m == "." ? std::string("Top") : m)
                    id += std::isalnum(static_cast<unsigned char>(ch)) ? ch : '_';
                md += "    " + id + "\n";
                map += (m == "." ? std::string("*") : m + "/**") + " -> " + id + "\n";
            }
            md += "```\n\nWhich files are in which part (the first glob that matches wins):\n\n```map\n" + map + "```\n";
            return [this, root, md] {
                std::string err;
                const std::string to = root + "/docs/architecture.md";
                if (fs_kind(to) != 0) return status_.notify("docs/architecture.md has been written since: check again", 1);
                if (!fs_mkdirs(root + "/docs", &err) || !fs_write(to, md, &err)) return status_.notify("Could not write " + to + ": " + err, 1);
                docs_.open_file(to.c_str());
                return status_.notify("Draw the arrows allowed between the parts in docs/architecture.md (one written to start from), then check again");
            };
        });
    }
    ArchSketch s;
    std::string why;
    if (!arch_sketch(text, &s, &why)) return status_.notify(leaf_of(sketch_path) + ": " + why, 1);
    read_files(*root, [this, s, root = *root, sketch_path](const std::vector<ArchFile>& files) -> std::function<void()> {
        return [this, s, root, sketch_path, r = arch_reflexion(s, arch_deps(files))] { reflexion_draw(root, sketch_path, s, r); };
    });
}

void ArchFeature::reflexion_draw(const std::string& root, const std::string& sketch_path, const ArchSketch& s, const ArchReflexion& r) {
    ArchUi& u = ui();
    u.edges.clear();
    std::vector<BuildProblem> problems;
    DiagramPage page;
    page.title = page.heading = "The architecture, checked";
    page.diagrams.push_back({"", arch_reflexion_mermaid(s, r), {}, "Red: not allowed by the sketch \xC2\xB7 dotted: allowed, never used."});
    for (const std::string& b : s.boxes) {  // (each part: what it may depend on, and what it does that it may not)
        std::string allowed, not_allowed;
        for (const auto& e : s.edges)
            if (e.first == b) allowed += (allowed.empty() ? "" : ", ") + e.second;
        for (const auto& [e, ds] : r.divergent)
            if (e.first == b) not_allowed += (not_allowed.empty() ? "" : ", ") + e.second + " (" + std::to_string(ds.size()) + ")";
        page.nodes.push_back({0, b, b + ": may depend on " + (allowed.empty() ? std::string("nothing") : allowed) + (not_allowed.empty() ? "" : "; not in the sketch: " + not_allowed), {}, 0, -1});
    }
    std::string& md = page.details;
    md = "# The architecture, checked\n\nThe sketch in [" + leaf_of(sketch_path) + "](" + sketch_path + ") against the code.\n\n";
    md += std::to_string(r.convergent.size()) + " as sketched, " + std::to_string(r.divergent.size()) + " not in the sketch, " + std::to_string(r.absent.size()) + " never used.\n\n";
    if (!r.divergent.empty()) {
        md += "## Not in the sketch\n\n";
        for (const auto& [e, ds] : r.divergent) {
            const std::string key = e.first + ">" + e.second;
            u.edges[key] = ds;
            md += "- **" + arch_md(e.first) + " \xE2\x86\x92 " + arch_md(e.second) + "**: [" + std::to_string(ds.size()) + (ds.size() == 1 ? " dependency" : " dependencies") + "](blit-arch:edge:" + key + ")";
            for (size_t k = 0; k < ds.size() && k < 3; ++k) md += (k ? ", " : " (") + arch_line_link(root, ds[k].from, ds[k].line);
            md += ds.size() > 3 ? ", \xE2\x80\xA6)\n" : ")\n";
            for (const ArchDep& d : ds) {
                BuildProblem b;
                b.path = root + "/" + d.from, b.line = d.line, b.severity = 2;
                b.message = e.first + " depends on " + e.second + ", which the architecture does not allow: " + d.why;
                b.code = "architecture";
                problems.push_back(std::move(b));
            }
        }
        md += "\n";
    }
    if (!r.absent.empty()) {
        md += "## Never used\n\n";
        for (const auto& e : r.absent) md += "- " + arch_md(e.first) + " \xE2\x86\x92 " + arch_md(e.second) + "\n";
        md += "\n";
    }
    if (!r.unmapped.empty()) {
        md += "## In no part\n\nNo glob of the map matches these:\n\n";
        for (size_t k = 0; k < r.unmapped.size() && k < 50; ++k) md += "- " + arch_md(r.unmapped[k]) + "\n";
    }
    if (!u.arch_problems) u.arch_problems = layout_.new_id();
    build_.build_crashes(u.arch_problems, "Architecture", std::move(problems));
    panels_.open_diagram(std::move(page));
    status_.notify(r.divergent.empty() ? "The code keeps to the architecture's sketch" : std::to_string(r.divergent.size()) + (r.divergent.size() == 1 ? " dependency between parts is" : " dependencies between parts are") + " not in the sketch");
}

void ArchFeature::link(const std::string& link) {
    ArchUi& u = ui();
    const std::string* root = workspace_.open_folder();
    if (!root) return;
    std::vector<ArchDep> ds;
    std::string title;
    if (link.starts_with("blit-arch:dsm:")) {
        const size_t k = static_cast<size_t>(std::atoll(link.c_str() + 14));
        if (k < u.cells.size()) ds = u.cells[k];
        title = "Dependencies behind the cell";
    } else if (link.starts_with("blit-arch:edge:")) {
        const auto it = u.edges.find(link.substr(15));
        if (it != u.edges.end()) ds = it->second;
        title = "Not in the sketch: " + link.substr(15);
    }
    if (ds.empty()) return status_.notify("Nothing behind it now: show the report again", 1);
    std::vector<ResultHit> hits;
    for (const ArchDep& d : ds) {
        ResultHit h;
        h.path = *root + "/" + d.from;
        h.line = d.line ? d.line - 1 : 0;
        h.label = "on " + d.to;
        hits.push_back(std::move(h));
    }
    views_.results_show(title, std::move(hits));
}

void ArchFeature::hotspots_show() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("The hotspot map: a project folder on this machine, in git", 1);
    status_.notify("Reading the history\xE2\x80\xA6");
    const std::string r = *root;
    tasks_.job([this, r](std::stop_token) -> std::function<void()> {
        std::string out;
        fs_run(r, git_guard_sh(r) + "git log --relative --no-merges --name-only --format=@@%H --since=12.months", &out, 30'000);
        auto churn = std::make_shared<std::map<std::string, u32>>(arch_churn(arch_commits(out, 200)));
        auto files = std::make_shared<std::vector<ArchFile>>(arch_files(r));
        return [this, r, churn, files] { hotspots_draw(r, *files, *churn); };
    });
}

void ArchFeature::hotspots_draw(const std::string& root, const std::vector<ArchFile>& files, const std::map<std::string, u32>& churn) {
    status_.unnotify("Reading the history\xE2\x80\xA6");
    if (files.empty()) return status_.notify("No source files in the project", 1);
    // The tree: folders, then files, by lines; each file's commits.
    auto tree = std::make_shared<SizeTree>();
    tree->nodes.push_back({});
    tree->nodes[0].name = leaf_of(root);
    auto heat = std::make_shared<std::map<u32, u32>>();
    std::map<std::string, u32> folder;
    u32 most = 1;
    struct Hot {
        std::string path;
        u32 lines, commits;
    };
    std::vector<Hot> hots;
    for (const ArchFile& f : files) {
        u32 parent = 0;
        std::string at;
        for (size_t s = f.path.find('/'), from = 0; s != std::string::npos; from = s + 1, s = f.path.find('/', from)) {
            at = f.path.substr(0, s);
            auto it = folder.find(at);
            if (it == folder.end()) {
                SizeNode n;
                n.name = f.path.substr(from, s - from), n.kind = SizeNode::kSection;
                it = folder.emplace(at, tree->add(parent, n)).first;
            }
            parent = it->second;
        }
        SizeNode n;
        n.name = leaf_of(f.path), n.size = std::max<u32>(1, f.lines), n.kind = SizeNode::kObject;
        const u32 id = tree->add(parent, n);
        const u32 c = churn.contains(f.path) ? churn.at(f.path) : 0;
        (*heat)[id] = c;
        most = std::max(most, c);
        hots.push_back({f.path, f.lines, c});
    }
    {
        // (a folder's size: its files' and its folders', from the deepest up)
        std::vector<u64> sum(tree->nodes.size(), 0);
        for (size_t i = tree->nodes.size(); i-- > 0;) {
            SizeNode& n = tree->nodes[i];
            if (n.kind == SizeNode::kObject) sum[i] = n.size;
            n.size = sum[i];
            if (i) sum[n.parent] += sum[i];
        }
    }
    size_sort(tree.get(), false, false);
    // The report: the files that are big and change often, first.
    std::ranges::sort(hots, [](const Hot& a, const Hot& b) { return static_cast<u64>(a.lines) * a.commits > static_cast<u64>(b.lines) * b.commits; });
    std::string md = "# Hotspots\n\nEach file's lines and its commits in the last 12 months (`git log`): a big file that changes often is where defects tend to be. The map beside: area is lines, red is commits.\n\n"
                     "| file | lines | commits |\n|---|---|---|\n";
    for (size_t k = 0; k < hots.size() && k < 40; ++k) {
        if (!hots[k].commits) break;
        md += "| [" + arch_md(hots[k].path) + "](" + root + "/" + hots[k].path + ") | " + std::to_string(hots[k].lines) + " | " + std::to_string(hots[k].commits) + " |\n";
    }
    report("hotspots", md);
    // The map: a picture tab after the report, painted on a worker.
    ArchUi& u = ui();
    if (!u.pic_doc || !panels_.tab_open(u.pic_doc)) {
        panels_.new_doc_behind([&](Doc& p) {
            p.title = "Hotspot map";
            p.read_only = true;
            u.pic_doc = p.id;
            u.picture = "hotspots:" + std::to_string(p.id) + ":0";
            static const u8 kClear[4] = {0, 0, 0, 0};
            panels_.picture_made(u.picture, kClear, 1, 1);
            p.image = panels_.picture_view(u.picture);
        });
    }
    const TabLooks lk = panels_.tab_looks();
    DiagramPalette pal;
    md_ink_colours(*lk.colours, lk.theme->bg, pal.ink);
    std::copy(lk.theme->bg, lk.theme->bg + 3, pal.bg);
    const std::string font_path = lk.font->path();
    const int font_index = lk.font->index();
    const float size = lk.font->px() / std::max(1.0f, lk.density);
    const float density = std::max(1.0f, lk.density);
    const std::vector<FontFile> fallbacks = font_fallbacks();
    const u64 pic = u.pic_doc, gen = ++u.gen;
    const std::string title = leaf_of(root);
    tasks_.job([this, tree, heat, most, pal, font_path, font_index, size, density, fallbacks, pic, gen, title](std::stop_token) -> std::function<void()> {
        DiagramFont font;
        font.open(font_path, font_index, fallbacks);
        const float W = 960, H = 600, top = size * 2.2f;
        Drawing dr;
        dr.w = W, dr.h = H + top;
        dr.text("Hotspots of " + title + ": area lines, red commits in the last 12 months", 4, size * 1.4f, size, pal.of(kMdText), font, 0, true);
        for (const SizeBox& b : size_treemap(*tree, 0, W, H, 3)) {
            const SizeNode& n = tree->nodes[b.node];
            RasterPath p;
            p.rect(b.x + 1, b.y + top + 1, std::max(0.f, b.w - 2), std::max(0.f, b.h - 2), 1);
            DiagramColour fill = pal.tone(kMdBorder, 0.15f);
            if (n.kind == SizeNode::kObject) {
                const auto it = heat->find(b.node);
                const float k = it == heat->end() || !it->second ? 0.f : 0.2f + 0.75f * std::sqrt(static_cast<float>(it->second) / static_cast<float>(most));
                fill = k > 0 ? pal.tone(kMdError, k) : pal.tone(kMdBorder, 0.3f);
            }
            dr.shape(std::move(p), fill, pal.of(kMdBorder), 1);
            const float fs = size * (n.kind == SizeNode::kObject ? 0.75f : 0.9f);
            if (b.w - 8 < fs * 3 || b.h < fs * 1.6f) continue;
            std::string name = n.name;
            while (!name.empty() && font.width(name, fs, false) > b.w - 8) name.pop_back();
            if (name.size() < 3) continue;
            dr.text(name, b.x + 4, b.y + top + (n.kind == SizeNode::kObject ? b.h / 2 + fs * 0.35f : fs * 1.15f), fs, pal.of(kMdText), font, 0, n.kind != SizeNode::kObject);
        }
        const float scale = std::min({density, 4096 / std::max(1.0f, dr.w), 4096 / std::max(1.0f, dr.h)});
        RasterImage img(std::max(1, static_cast<int>(std::ceil(dr.w * scale))), std::max(1, static_cast<int>(std::ceil(dr.h * scale))));
        diagram_paint(dr, scale, font, &img);
        auto px = std::make_shared<std::vector<u8>>(std::move(img.pixels()));
        const int w = img.w(), h = img.h();
        const float bg[3] = {pal.bg[0] * 255, pal.bg[1] * 255, pal.bg[2] * 255};
        for (size_t i = 0; i + 3 < px->size(); i += 4) {
            const float a = (*px)[i + 3] / 255.f;
            for (int c = 0; c < 3; ++c) (*px)[i + static_cast<size_t>(c)] = static_cast<u8>(std::min(255.f, (*px)[i + static_cast<size_t>(c)] + bg[c] * (1 - a)));
            (*px)[i + 3] = 255;
        }
        return [this, px, w, h, pic, gen] {
            ArchUi& a = ui();
            Doc* d = docs_.find_doc(pic);
            if (!d || gen != a.gen) return;
            a.picture = "hotspots:" + std::to_string(pic) + ":" + std::to_string(gen) + "/" + d->title;
            panels_.picture_made(a.picture, px->data(), w, h, true);
            if (d->image) ImageTabs::repoint(*d->image, a.picture);
            status_.redraw();
        };
    });
}

// ---------------------------------------------------------------- docs that stay true

void ArchFeature::docs_check() {
    const std::string* root = workspace_.open_folder();
    if (!root || is_remote(*root)) return status_.notify("Checking the docs: a project folder on this machine", 1);
    read_files(*root, [this, root = *root](const std::vector<ArchFile>& files) -> std::function<void()> {
        std::set<std::string> known = arch_words(files);
        // (every file's name, anywhere in the project: a bare name in a doc is enough)
        std::vector<std::string> mds;
        std::function<void(const std::string&, int)> walk = [&](const std::string& dir, int depth) {
            if (depth > 8) return;
            for (const FsEntry& e : fs_list(dir)) {
                if (e.dir) {
                    if (e.name.starts_with(".") || e.name.starts_with("build") || e.name == "node_modules" || e.name == "third_party" || e.name == "vendor" || e.name == "extern") continue;
                    walk(dir + "/" + e.name, depth + 1);
                    continue;
                }
                known.insert("\x01" + e.name);
                if (e.name.ends_with(".md") && mds.size() < 2000) mds.push_back(dir + "/" + e.name);
            }
        };
        walk(root, 0);
        std::vector<BuildProblem> problems;
        for (const std::string& md : mds) {
            std::string text;
            if (!fs_read(md, &text)) continue;
            for (const ArchStale& s : arch_stale_refs(text, md.substr(0, md.rfind('/')), root, known)) {
                BuildProblem b;
                b.path = md, b.line = s.line, b.severity = 2;
                b.message = "`" + s.ref + "`: " + s.why + " (the code it names moved or went)";
                b.code = "stale-reference";
                problems.push_back(std::move(b));
            }
        }
        return [this, problems, of = mds.size()] {
            ArchUi& u = ui();
            if (!u.doc_problems) u.doc_problems = layout_.new_id();
            const size_t n = problems.size();
            build_.build_crashes(u.doc_problems, "Docs", problems);
            status_.notify(n ? std::to_string(n) + (n == 1 ? " code reference in the docs names" : " code references in the docs name") + " nothing in the project (in Problems)"
                     : "Every code reference in the project's " + std::to_string(of) + " Markdown files resolves");
        };
    }, true);  // (every language: a doc names a Rust or Go function as well)
}

namespace {

// "ADR-7", "ADR 0007", "adr-7" at or around a column of a line: its number (-1: none).
int adr_at(std::string_view line, size_t col) {
    for (size_t i = 0; i + 3 < line.size(); ++i) {
        if ((i > 0 && std::isalnum(static_cast<unsigned char>(line[i - 1]))) || std::tolower(static_cast<unsigned char>(line[i])) != 'a' || std::tolower(static_cast<unsigned char>(line[i + 1])) != 'd' || std::tolower(static_cast<unsigned char>(line[i + 2])) != 'r')
            continue;
        size_t j = i + 3;
        if (j < line.size() && (line[j] == '-' || line[j] == ' ' || line[j] == '_')) ++j;
        size_t k = j;
        while (k < line.size() && std::isdigit(static_cast<unsigned char>(line[k]))) ++k;
        if (k == j) continue;
        if (col == std::string_view::npos || (col >= i && col <= k)) return std::atoi(std::string(line.substr(j, k - j)).c_str());
    }
    return -1;
}

// The decision records: docs/adr (or doc/adr, adr, docs/decisions), each file's number from its name (0007-use-dma.md, adr-7.md).
std::map<int, std::string> adr_files(const std::string& root) {
    std::map<int, std::string> out;
    for (const char* d : {"docs/adr", "doc/adr", "adr", "docs/decisions", "docs/architecture/decisions"})
        for (const FsEntry& e : fs_list(root + "/" + d)) {
            if (e.dir || !e.name.ends_with(".md")) continue;
            size_t i = 0;
            while (i < e.name.size() && !std::isdigit(static_cast<unsigned char>(e.name[i]))) ++i;
            if (i < e.name.size()) out.emplace(std::atoi(e.name.c_str() + i), root + "/" + d + "/" + e.name);
        }
    return out;
}

}  // namespace

void ArchFeature::adr_go() {
    const std::string* root = workspace_.open_folder();
    if (!root || !docs_.front_doc()) return status_.notify("No project folder", 1);
    Editor& ed = docs_.front_doc()->ed;
    const u64 line = ed.buf.line_of(ed.cursor());
    const u64 start = ed.buf.line_start(line);
    const u64 end = line + 1 < ed.buf.line_count() ? ed.buf.line_start(line + 1) : ed.buf.size();
    const std::string text = ed.buf.text(start, end - start);
    int n = adr_at(text, ed.cursor() - start);
    if (n < 0) n = adr_at(text, std::string_view::npos);
    if (n < 0) return status_.notify("No decision named here (ADR-7)", 1);
    const std::map<int, std::string> adrs = adr_files(*root);
    const auto it = adrs.find(n);
    if (it == adrs.end()) return status_.notify("No ADR-" + std::to_string(n) + " in docs/adr", 1);
    docs_.open_file(it->second.c_str());
}

void ArchFeature::adr_cited() {
    const std::string* root = workspace_.open_folder();
    if (!root || !docs_.front_doc() || docs_.front_doc()->ed.path.empty()) return status_.notify("A decision record (docs/adr/0007-….md) in front", 1);
    const std::string path = full_path(docs_.front_doc()->ed.path);
    int n = -1;
    for (const auto& [k, p] : adr_files(*root))
        if (p == path) n = k;
    if (n < 0) return status_.notify("Not one of the project's decision records (docs/adr)", 1);
    read_files(*root, [this, n, root = *root](const std::vector<ArchFile>& files) -> std::function<void()> {
        std::vector<ResultHit> hits;
        for (const ArchFile& f : files) {
            u32 line = 0;
            for (size_t at = 0; at < f.text.size(); ++line) {
                size_t e = f.text.find('\n', at);
                if (e == std::string::npos) e = f.text.size();
                const std::string_view l = std::string_view(f.text).substr(at, e - at);
                if (adr_at(l, std::string_view::npos) == n) {
                    ResultHit h;
                    h.path = root + "/" + f.path, h.line = line;
                    h.label = "cites ADR-" + std::to_string(n);
                    hits.push_back(std::move(h));
                }
                at = e + 1;
            }
        }
        return [this, n, hits] {
            if (hits.empty()) return status_.notify("No code cites ADR-" + std::to_string(n));
            views_.results_show("The code that cites ADR-" + std::to_string(n), hits);
        };
    });
}

}  // namespace blit
