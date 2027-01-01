// "Show the Simulink model" (slx.hpp): an .slx read as it is, without
// Simulink, its systems drawn on a page with their sample times, algebraic
// loops and the code generated from them (slxpage.hpp); "Run the Simulink
// model (sim)": sim() in the MATLAB kept at its prompt, each logged signal a
// figure (the Plots tab's, as any MATLAB figure); "Go to the generated code,
// or back to its source" (gencode.hpp): from a block, or from a line of a
// function in any language whose generator says where its output is from; and
// "Compare fixed point with floating point…" (fixcompare.hpp).

#include <algorithm>
#include <memory>

#include "appslx.hpp"
#include "doc.hpp"
#include "fixcompare.hpp"
#include "fsio.hpp"
#include "gencode.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "missing.hpp"
#include "mltbx.hpp"
#include "remote.hpp"
#include "slx.hpp"
#include "slxflow.hpp"
#include "slxpage.hpp"
#include "strutil.hpp"

namespace blit {

// A model as it was read, and the code found that was generated from it.
struct SlxFeature::Read {
    std::string path, why;
    SlxModel model;
    SlxFlow flow;
    GenLinks links;
};

namespace {

constexpr size_t kMostFiles = 20'000;
constexpr int kDeep = 12;

std::string stem(const std::string& path) {
    const std::string name(path_base(path));
    return name.substr(0, name.rfind('.'));
}

// Every file under a folder that says it was generated, and from what.
// `text`: the one in front as its tab has it.
std::vector<GenFile> generated_under(const std::string& root, const std::string& front, const std::string& text) {
    std::vector<GenFile> out;
    if (root.empty()) return out;
    for (const std::string& f : files_under(root, {".c", ".h", ".cpp", ".cc", ".cxx", ".hpp", ".v", ".sv", ".svh", ".vh", ".vhd", ".vhdl"}, kDeep, kMostFiles)) {
        if (f == front) continue;
        std::string t;
        if (!fs_read(f, &t, 4096) || !gen_head(t) || !fs_read(f, &t, 16u << 20)) continue;
        if (GenFile g = gen_read(f, t); !g.marks.empty() || !g.systems.empty()) out.push_back(std::move(g));
    }
    if (!front.empty() && gen_name(front)) out.push_back(gen_read(front, text));
    return out;
}

bool model_read(const std::string& path, SlxModel* m, std::string* why) {
    std::string bytes;
    if (!fs_read(path, &bytes, 512u << 20)) return *why = "it could not be read", false;
    return slx_read(std::move(bytes), stem(path), m, why);
}

}  // namespace

void SlxFeature::pick(std::function<void(const std::string&)> then) {
    if (const std::string path = docs_.front_path(); is_slx_path(path)) return then(path);
    const std::string root = workspace_.build_root();
    if (root.empty() || is_remote(root)) return status_.notify("A Simulink model: an .slx in the project", 1);
    auto files = std::make_shared<std::vector<std::string>>(files_under(root, {".slx", ".SLX"}, 6, 500));
    if (files->empty()) return status_.notify("The project has no Simulink model (.slx)", 1);
    if (files->size() == 1) return then(files->front());
    std::vector<std::string> items;
    for (const std::string& f : *files) items.push_back(f.substr(root.size() + 1));
    status_.choose("Simulink model", std::move(items), [files, then = std::move(then)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < files->size()) then((*files)[static_cast<size_t>(i)]);
    });
}

std::string SlxFeature::code_root(const std::string& path) {
    const std::string root = workspace_.build_root();
    if (!root.empty() && !is_remote(root) && (path.empty() || path.starts_with(root + "/"))) return root;
    return path.empty() ? std::string() : parent_of(path);
}

void SlxFeature::work(std::function<std::function<void()>()> make) {
    ++busy_;
    tasks_.job([this, make = std::move(make)](std::stop_token) -> std::function<void()> {
        return [this, done = make()] {
            --busy_;
            if (done) done();
            status_.redraw();
        };
    });
}

void SlxFeature::show() {
    pick([this](const std::string& path) { open(path, nullptr); });
}

void SlxFeature::open(const std::string& path, std::shared_ptr<SlxCompared> compared) {
    work([this, path, compared, root = code_root(path)]() -> std::function<void()> {
        auto r = std::make_shared<Read>();
        r->path = path;
        if (model_read(path, &r->model, &r->why)) r->flow = slx_flow(r->model), r->links = gen_links(r->model, r->flow, generated_under(root, {}, {}));
        return [this, r, compared] {
            if (!r->why.empty()) return status_.notify(std::string(path_base(r->path)) + ": " + r->why, 1);
            show_read(r, compared, ~size_t{0});
        };
    });
}

void SlxFeature::show_read(const std::shared_ptr<Read>& r, const std::shared_ptr<SlxCompared>& compared, size_t chosen) {
    DiagramPage page = slx_page(r->model, r->flow, r->links, compared.get(), r->path, chosen);
    const std::string said = page.said;
    const u64 tab = panels_.open_diagram(std::move(page));
    std::erase_if(shown_, [&](const auto& s) { return s.first == tab || !panels_.tab_open(s.first); });
    shown_.emplace_back(tab, r);
    if (compared) status_.notify(r->model.name + ": " + said);
}

// MATLAB runs on this machine: it can add no folder of another one to its path.
bool SlxFeature::runs_here(const std::string& path) {
    if (!is_remote(path)) return true;
    status_.notify(std::string(path_base(path)) + " is on another machine, and Simulink runs on this one: open a copy of it here", 1);
    return false;
}

void SlxFeature::run() {
    pick([this](const std::string& path) {
        if (!runs_here(path)) return;
        const std::string dir = parent_of(path);
        std::string name = path.substr(path.rfind('/') + 1);
        name = name.substr(0, name.size() - 4);
        // (Its folder on the path for the run; the logged signals and the outputs, each plotted.)
        const std::string code = "addpath(" + matlab_quote(dir) + "); blit_out = sim(" + matlab_quote(name) + "); "
                                 "for blit_d = intersect({'logsout', 'yout'}, who(blit_out)), blit_s = blit_out.get(blit_d{1}); "
                                 "if isa(blit_s, 'Simulink.SimulationData.Dataset'), for blit_k = 1:blit_s.numElements, blit_e = blit_s.getElement(blit_k); "
                                 "figure('Name', char(blit_e.Name)); plot(blit_e.Values); title(char(blit_e.Name), 'Interpreter', 'none'); grid on; end, end, end; "
                                 "clear blit_d blit_s blit_k blit_e; disp(blit_out)";
        matlab_.matlab_command(code, true, [this, name](int status) {
            status_.notify(status == 0 ? name + " simulated: its logged signals in the Plots tab, its output in blit_out" : name + " did not simulate: see the command window", status == 0 ? 0 : 1);
        });
    });
}

void SlxFeature::to_place(std::vector<GenPlace> places) {
    auto there = [this](const GenPlace& p) {
        if (!docs_.open_place(p.file, p.from, 0)) status_.notify("Could not open " + p.file, 1);
    };
    if (places.size() == 1) return there(places[0]);
    std::vector<std::string> items;
    for (const GenPlace& p : places) items.push_back(std::string(path_base(p.file)) + ":" + std::to_string(p.from) + "  " + p.text);
    status_.choose("Its generated code", std::move(items), [there, places = std::move(places)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < places.size()) there(places[static_cast<size_t>(i)]);
    });
}

// From a model's tab: the block chosen. From a generated file: the block or
// the source line the code at the cursor is from. From any other file: what
// was generated from the cursor's line.
void SlxFeature::go() {
    const Doc* const front = docs_.front_doc();
    if (!front) return status_.notify("A model, a function or its generated code in front", 1);
    if (front->diagram) {
        const auto it = std::ranges::find(shown_, front->id, [](const auto& s) { return s.first; });
        if (it == shown_.end()) return status_.notify("This diagram is no model's with generated code", 1);
        std::string node;
        panels_.diagram_follows(&node);
        const Read& r = *it->second;
        for (const auto& [block, places] : r.links.of) {
            const SlxAt& at = r.flow.blocks[block];
            if (slx_node_id(r.model.systems[at.system].blocks[at.block].sid) == node) return to_place(places);
        }
        if (node.empty()) return status_.notify("Choose a block first (j, k)", 1);
        return status_.notify(r.links.files ? "No generated line names this block: it may be part of another's"
                                            : "No code generated from " + r.model.name + " found under " + code_root(r.path) + ": it has to be generated with comments that name its blocks (HDL Coder: Traceability style, Comment Based)", 1);
    }
    std::string path = docs_.front_file();
    if (path.empty()) return status_.notify("A model, a function or its generated code in front", 1);
    path = full_path(path);
    if (is_remote(path)) return status_.notify("Generated code is looked for on this machine only", 1);
    if (is_slx_path(path)) return show();
    const std::string text = docs_.front_text();
    const u32 line = static_cast<u32>(docs_.front_cursor_line()) + 1;
    work([this, path, text, line, root = code_root(path)]() -> std::function<void()> {
        auto say = [this](std::string what) { return [this, what = std::move(what)] { status_.notify(what, 1); }; };
        const std::vector<GenFile> files = generated_under(root, path, text);
        const GenFile* const mine = !files.empty() && files.back().path == path && gen_head(std::string_view(text).substr(0, 4096)) ? &files.back() : nullptr;
        if (!mine || mine->marks.empty()) {
            u32 from = line;
            std::vector<GenPlace> places = gen_from_line(files, path, &from);
            if (places.empty()) return say(files.empty() ? "No generated code found under " + root : "No generated code says it is from " + std::string(path_base(path)) + (mine ? "" : ": it has to be generated with its source as comments (MATLAB Coder: MATLABSourceComments)"));
            return [this, places, from, line] {
                if (from != line) status_.notify("Nothing was generated from this line itself: line " + std::to_string(from) + "'s");
                to_place(places);
            };
        }
        // A model's: the one whose blocks it names.
        std::string source;
        u32 at = 0;
        const bool from_source = gen_source_at(*mine, line, &source, &at);
        if (std::ranges::any_of(mine->marks, [](const GenMark& k) { return k.kind != GenMark::kPlace; })) {
            for (const std::string& f : files_under(root, {".slx", ".SLX"}, kDeep, 500)) {
                auto r = std::make_shared<Read>();
                r->path = f;
                if (!model_read(f, &r->model, &r->why)) continue;
                r->flow = slx_flow(r->model), r->links = gen_links(r->model, r->flow, files);
                if (!r->links.by_file.contains(path)) continue;
                bool near = false;
                const size_t block = r->links.at(path, line, &near);
                if (block == ~size_t{0} && from_source) break;
                if (block == ~size_t{0}) return say("No block is named at this line or just above it");
                return [this, r, block, near] {
                    show_read(r, nullptr, block);
                    if (near) status_.notify("The block named last above that line: " + slx_path(r->model, r->flow.blocks[block]));
                };
            }
            if (!from_source) return say("The model it was generated from" + (mine->model.empty() ? std::string() : " (" + mine->model + ")") + " was not found under " + root);
        }
        if (!from_source) return say("Nothing at this line or just above it says where it is from");
        if (source.starts_with("/") && fs_kind(source) == 1) return [this, source, at] { docs_.open_place(source, at, 0); };
        const std::string ending = source.find('.') == std::string::npos ? std::string(".m") : source.substr(source.rfind('.'));
        for (const std::string& f : files_under(root, {ending}, kDeep, kMostFiles))
            if (gen_names(source, f)) return [this, f, at] { docs_.open_place(f, at, 0); };
        return say("Its source, " + source + " line " + std::to_string(at) + ", was not found under " + root);
    });
}

void SlxFeature::compare() {
    const std::vector<std::string> ways = {"A Simulink model, run twice in MATLAB: as designed, and in double", "Two tables of signals over time (CSV): one fixed, one floating\xE2\x80\xA6"};
    status_.choose("Compare fixed point with floating point", ways, [this](int i) {
        if (i == 0) pick([this](const std::string& path) { run_twice(path); });
        else if (i == 1) tables();
    });
}

// How far apart they may be asked, then shown on the model (or, with none
// whose blocks they name, on a page of their own).
void SlxFeature::compared(const std::string& model, std::shared_ptr<SlxCompared> c) {
    status_.ask("How far apart they may be (2 steps of the type, 0.1%, 0.01)", tolerance_, [this, model, c](const std::string& typed) -> std::string {
        FixTolerance tol;
        if (!fix_tolerance_read(typed, &tol)) return "Not a distance: \"2 steps\", \"0.1%\" or \"0.01\"";
        tolerance_ = typed;
        work([this, model, c, tol, root = code_root(model)]() -> std::function<void()> {
            const auto all = std::make_shared<SlxCompared>(slx_compare(std::move(c->signals), tol, c->what));
            auto r = std::make_shared<Read>();
            r->path = model;
            if (!model.empty() && model_read(model, &r->model, &r->why)) {
                r->flow = slx_flow(r->model);
                if (std::ranges::any_of(slx_signal_blocks(r->model, r->flow, all->signals), [](size_t b) { return b != ~size_t{0}; })) {
                    r->links = gen_links(r->model, r->flow, generated_under(root, {}, {}));
                    return [this, r, all] { show_read(r, all, ~size_t{0}); };
                }
            }
            return [this, all] {
                DiagramPage page = fix_page(*all);
                const std::string said = page.said;
                panels_.open_diagram(std::move(page));
                status_.notify(said);
            };
        });
        return {};
    });
}

void SlxFeature::run_twice(const std::string& path) {
    if (!runs_here(path)) return;
    const std::string name = stem(path), numbers = cache_dir() + "/matlab/fixfloat-" + name + ".bin";
    const std::string busy = "Running " + name + " twice (as designed, and in double)\xE2\x80\xA6";
    std::string err;
    if (!fs_mkdirs(cache_dir() + "/matlab", &err)) return status_.notify(err, 1);
    status_.notify(busy);
    matlab_.matlab_question("fixfloat", {path, numbers}, [this, path, name, numbers, busy](const std::string& json, const std::string& why) {
        status_.unnotify(busy);
        if (!why.empty()) {
            for (const std::string& p : matlab_missing_products(why)) missing_note("matlab:" + p, "");
            return status_.notify(name + " did not run: " + why.substr(0, why.find('\n')), 1, why);
        }
        std::string bytes, bad;
        auto c = std::make_shared<SlxCompared>();
        if (!fs_read(numbers, &bytes, 2u << 30) || !fix_run_read(json, bytes, &c->signals, &bad)) return status_.notify(name + "'s two runs could not be read" + (bad.empty() ? "" : ": " + bad), 1);
        if (c->signals.empty()) return status_.notify(name + " has no signal that could be logged", 1);
        c->what = name + " run twice by sim: as designed, and in double";
        compared(path, c);
    });
}

void SlxFeature::tables() {
    // (The model they may be a run of: the one on show, the one in front, or the project's only one.)
    std::string model;
    if (const Doc* const d = docs_.front_doc(); d && d->diagram) {
        if (const auto it = std::ranges::find(shown_, d->id, [](const auto& s) { return s.first; }); it != shown_.end()) model = it->second->path;
    } else if (is_slx_path(docs_.front_path())) {
        model = docs_.front_path();
    }
    const std::string root = workspace_.build_root();
    if (model.empty() && !root.empty() && !is_remote(root))
        if (const std::vector<std::string> all = files_under(root, {".slx", ".SLX"}, 6, 2); all.size() == 1) model = all[0];
    status_.ask_file("The fixed-point run (a row of names, then a row of numbers a time)", root.empty() ? std::string() : root + "/", [this, model](const std::string& a) -> std::string {
        if (a.empty()) return {};
        const std::string fixed = full_path(a);
        const auto read = [](const std::string& file, FixTable* table) -> std::string {  // (why it cannot be)
            std::string text, why = "it could not be read";
            return fs_read(file, &text, 1u << 30) && fix_table_read(text, table, &why) ? std::string() : std::string(path_base(file)) + ": " + why;
        };
        auto first = std::make_shared<FixTable>();
        if (std::string why = read(fixed, first.get()); !why.empty()) return why;
        status_.ask_file("The floating-point run", parent_of(fixed) + "/", [this, model, fixed, read, first](const std::string& b) -> std::string {
            if (b.empty()) return {};
            const std::string floating = full_path(b);
            FixTable second;
            if (std::string why = read(floating, &second); !why.empty()) return why;
            auto c = std::make_shared<SlxCompared>();
            c->signals = fix_tables(*first, second);
            c->what = std::string(path_base(fixed)) + " and " + std::string(path_base(floating));
            if (c->signals.empty()) return "No column of " + std::string(path_base(fixed)) + " has a name that is in " + std::string(path_base(floating));
            compared(model, c);
            return {};
        });
        return {};
    });
}

}  // namespace blit
