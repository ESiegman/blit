// The struct at the cursor laid out in other ways. The file in front is
// compiled with its own command for its debug information, which says where
// each field lies (any compiler that writes DWARF); the loops that go
// through arrays of the struct, and every place that uses them, are read
// from the project's C and C++ files (layoutread.hpp). The page has the
// cache lines each loop brings in for each layout (layoutplan.hpp); a
// layout chosen is made as a change to look over (layoutedit.hpp).
//
// Nothing is kept: each time it is asked, both are read again.
#include "appdatalayout.hpp"

#include <algorithm>
#include <set>
#include <stop_token>
#include <utility>
#include <vector>

#include "appclang.hpp"
#include "appspeed.hpp"
#include "binfile.hpp"
#include "cacheshare.hpp"
#include "config.hpp"
#include "debuginfo.hpp"
#include "doc.hpp"
#include "findmore.hpp"
#include "fsio.hpp"
#include "layoutedit.hpp"
#include "lsp.hpp"
#include "markdown.hpp"
#include "textbox.hpp"

namespace blit {

struct LayoutPlanned {
    std::vector<LayoutSource> files;  // (the texts nothing would change left out)
    std::string root;
    LayoutText text;
    LayoutCode code;
    LayoutStruct s;
    std::vector<DataLayout> all;
    std::vector<LayoutChange> changes;  // to each of `all`
    u32 line = 64;
    std::string note;  // the compiler, where it is one of your own, and the options set for the file
};

namespace {

std::string leaf(const std::string& path) { return path.substr(path.rfind('/') + 1); }
std::string places(size_t n) { return std::to_string(n) + (n == 1 ? " place" : " places"); }
std::string at_line(const LayoutPlanned& p, const LayoutPlace& at) { return leaf(p.files[at.file].path) + ":" + std::to_string(layout_line_of(p.files[at.file].text, at.at)); }

// What converting to a layout leaves, for the page.
std::string leaves(const LayoutPlanned& p, const LayoutChange& c) {
    if (!c.why.empty()) return "blit does not convert to it: " + c.why;
    std::string out;
    if (!c.left.empty()) out = "Converting leaves " + places(c.left.size()) + " to change by hand, the first at " + at_line(p, c.left[0]) + " (" + c.left[0].why + ")";
    for (const LayoutPlace& l : c.stay) out += (out.empty() ? "" : ". ") + l.why + " (" + at_line(p, l) + ")";
    return out;
}

// All that is worked out off the main thread. `why`: what stops it.
std::shared_ptr<LayoutPlanned> planned(const std::string& front, u64 at, const std::string& object, int line, const CodeProject& project, std::stop_token stop, std::string* why) {
    auto p = std::make_shared<LayoutPlanned>();
    const std::shared_ptr<const DebugInfo> info = code_debug_info(object, stop, why);
    if (!info) return nullptr;
    const auto text_of = [&](const std::string& path) {
        std::string text;
        if (const auto it = project.open.find(path); it != project.open.end()) text = it->second;
        else (void)fs_read(path, &text, kCodeFileMost);
        return text;
    };
    p->files.push_back({front, text_of(front)});
    for (const std::string& path : code_files(project.root, front, project.how, stop)) {
        if (stop.stop_requested()) return nullptr;
        if (path != front) p->files.push_back({path, text_of(path)});
    }
    p->root = project.root.empty() ? front.substr(0, front.rfind('/')) : project.root;
    if (!layout_text(p->files, 0, at, &p->text, why)) return nullptr;
    const std::string& declared = p->files[p->text.file].path;
    if (project.open.contains(declared)) return *why = "save " + leaf(declared) + " first: its compiler reads it from the disk", nullptr;
    if (!layout_struct(*info, p->text, declared, &p->s, why)) return nullptr;
    p->code = layout_code(p->files, p->text);
    p->all = data_layouts(p->s, p->code.loops);
    std::set<size_t> keep{0, p->text.file};
    const auto kept = [&](const std::vector<LayoutPlace>& of) {
        for (const LayoutPlace& l : of) keep.insert(l.file);
    };
    kept(p->code.bytes), kept(p->code.others);
    for (const DataLayout& d : p->all) {
        if (stop.stop_requested()) return nullptr;
        LayoutChange c = layout_change(p->files, p->text, p->code, d);
        for (const auto& [file, edits] : c.files) keep.insert(file);
        kept(c.left), kept(c.stay);
        p->changes.push_back(std::move(c));
    }
    for (size_t f = 0; f < p->files.size(); ++f)
        if (!keep.contains(f)) p->files[f].text = {};
    p->line = code_line(line, info->file().machine);
    return p;
}

}  // namespace

DataLayoutFeature::DataLayoutFeature(BufferAccess& docs, PanelHost& panels, ViewAccess& views, Status& status, Workspace& workspace, TaskRunner& tasks, RefactorAccess& refactors, ClangFeature& compile)
    : docs_(docs), panels_(panels), views_(views), status_(status), workspace_(workspace), tasks_(tasks), refactors_(refactors), compile_(compile) {}

void DataLayoutFeature::failed(const std::string& why) {
    asking_ = false;
    status_.notify("The struct's layouts are not known: " + why, 1);
}

void DataLayoutFeature::plan(std::function<void(const Planned&)> then) {
    const Doc* const d = docs_.front_doc();
    if (!code_doc(d)) return status_.notify("A struct's layouts are compared in a C or C++ file saved on this machine: open one");
    if (asking_) return status_.notify("A struct's layouts are being worked out");
    if (d->ed.modified()) return status_.notify("Save " + leaf(d->ed.path) + " first: its compiler reads it from the disk", 1);
    const std::string front = full_path(d->ed.path);
    CodeCommand c = code_command(compile_, workspace_, front);
    if (c.words.empty()) return status_.notify("No compile command for " + leaf(front), 1);
    asking_ = true;
    status_.notify("Compiling " + leaf(c.source) + " for where its structs' fields lie\xE2\x80\xA6");
    const std::string cc = c.words[0];
    tasks_.host_run("", {cc, "--version"}, c.dir, [this, c, cc, front, at = d->ed.cursor(), then = std::move(then)](int code, const std::string& version, const std::string&) mutable {
        if (code != 0 || version.empty()) return failed(cc + " does not run: the file's own compiler is what is asked");
        const std::string object = code_object(front);
        tasks_.host_run("", share_command(c.words, version, object), c.dir, [this, front, at, object, note = c.note, then = std::move(then)](int ended, const std::string&, const std::string& said) mutable {
            if (ended != 0) return failed(code_error(said));
            tasks_.job([this, front, at, object, note, line = workspace_.config().perf_cache_line, project = code_project(docs_, workspace_), then = std::move(then)](std::stop_token stop) -> std::function<void()> {
                std::string why;
                const std::shared_ptr<LayoutPlanned> p = planned(front, at, object, line, project, stop, &why);
                if (stop.stop_requested()) return {};
                if (!p) return [this, why] { failed(why); };
                p->note = note;
                return [this, p, then] {
                    asking_ = false;
                    const size_t loops = p->code.loops.size();
                    status_.notify(p->s.name + ": " + (loops ? std::to_string(loops) + (loops == 1 ? " loop goes" : " loops go") + " through arrays of it" : "no loop goes through an array of it"));
                    then(p);
                };
            });
        });
    });
}

void DataLayoutFeature::show() {
    plan([this](const Planned& p) { page(*p); });
}
void DataLayoutFeature::convert() {
    plan([this](const Planned& p) { choose(p); });
}

void DataLayoutFeature::page(const LayoutPlanned& p) {
    LayoutPage g;
    g.path = p.files[p.text.file].path, g.at = p.text.line;
    g.line = p.line, g.root = p.root;
    for (size_t i = 1; i < p.all.size(); ++i)
        if (std::string said = leaves(p, p.changes[i]); !said.empty()) g.about.emplace_back(p.all[i].kind, std::move(said));
    for (const LayoutPlace& l : p.code.others) g.notes.push_back(at_line(p, l) + ": " + l.why);
    for (const LayoutPlace& l : p.code.bytes) g.notes.push_back(at_line(p, l) + ": " + l.why);
    const std::string dir = cache_dir() + "/layouts", path = dir + "/" + p.s.name + ".md", page = layout_page(p.s, p.all, p.code.loops, g);
    // (Under its heading: what it was compiled with, where that is not the file's own compiler and options alone.)
    const size_t head = page.find("\n\n");
    const std::string md = p.note.empty() || head == std::string::npos ? page : page.substr(0, head + 2) + "Compiled with " + md_escape(p.note) + ".\n\n" + page.substr(head + 2);
    std::string err;
    (void)fs_mkdirs(dir, &err);  // (what is made in it says if this failed)
    if (!fs_write(path, md, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
    panels_.open_report(path, &md);
}

void DataLayoutFeature::choose(const Planned& p) {
    if (p->all.size() < 2) return status_.notify("No other layout of " + p->s.name + " brings in fewer cache lines or takes less room", 1);
    std::vector<std::string> items;
    for (size_t i = 1; i < p->all.size(); ++i) items.push_back(layout_offer(p->s, p->all, p->code.loops, i, p->line) + (p->changes[i].why.empty() ? "" : " (not converted: " + p->changes[i].why + ")"));
    status_.choose("Lay " + p->s.name + " out as", std::move(items), [this, p](int i) {
        if (i >= 0) change(*p, static_cast<size_t>(i) + 1);
    });
}

void DataLayoutFeature::change(const LayoutPlanned& p, size_t to) {
    const LayoutChange& c = p.changes[to];
    const std::string title = layout_title(p.all[to].kind);
    if (!c.why.empty()) return status_.notify(p.s.name + " is not converted: " + c.why, 1);
    auto e = std::make_shared<LspWorkspaceEdit>();
    e->utf16 = false;
    for (const auto& [file, edits] : c.files) {
        // What it was worked out for, still?
        const LayoutSource& f = p.files[file];
        std::string now;
        const Doc* open = nullptr;
        for (const Doc* d : docs_.open_docs())
            if (code_doc(d) && full_path(d->ed.path) == f.path) open = d;
        if (open) now = open->ed.buf.text(0, open->ed.buf.size());
        else (void)fs_read(f.path, &now, kCodeFileMost);
        if (now != f.text) return status_.notify(leaf(f.path) + " changed meanwhile: ask again", 1);
        e->files.push_back({f.path, plan_places(f.text, edits)});
    }
    std::vector<ResultHit> hits;
    for (const LayoutPlace& l : c.left) {
        const auto edits = c.files.find(l.file);
        const std::string& was = p.files[l.file].text;
        const std::string text = edits == c.files.end() ? was : plan_made(was, edits->second);
        const u64 at = std::min<u64>(edits == c.files.end() ? l.at : layout_moved(edits->second, l.at), text.size());
        ResultHit h;
        h.path = p.files[l.file].path, h.label = l.why;
        h.line = layout_line_of(text, at) - 1;
        const size_t from = at ? text.rfind('\n', at - 1) + 1 : 0;
        h.col = static_cast<u32>(at - from);
        h.text = text.substr(from, text.find('\n', from) - from);
        hits.push_back(std::move(h));
    }
    RefactorAsk ask;
    ask.title = p.s.name + ": " + title;
    ask.what = "the layout's change";
    ask.done = "Converted " + p.s.name;
    if (!hits.empty()) ask.note = ", " + places(hits.size()) + " left to change by hand";
    ask.edit = std::move(e);
    const size_t left = hits.size();
    if (left) ask.then = [this, hits = std::move(hits), name = p.s.name](bool made) {
        if (made) views_.results_show("Left to change by hand: " + name, hits);
    };
    refactors_.refactor_show(std::move(ask));
    std::string said;
    if (left) said = places(left) + " cannot be changed for you, and will not compile until changed by hand: they are listed once this is made";
    for (const LayoutPlace& l : c.stay) said += (said.empty() ? "" : "; ") + l.why;
    if (!p.code.bytes.empty()) said += (said.empty() ? "" : "; ") + at_line(p, p.code.bytes[0]) + ": " + p.code.bytes[0].why;
    if (!said.empty()) status_.notify(said, 1);
}

}  // namespace blit
