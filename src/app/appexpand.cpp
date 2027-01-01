// "Show the C++ written out plainly beside the file": the file's own compile
// command asks its compiler for the syntax tree, from which the file is
// written again with what the source leaves unsaid (cxxexpand.hpp). The
// text is then compiled with the same command, and what does not compile
// written out is put back as it was, until all of it does. Where the file's
// compiler has no reader, or "Write the C++ out as another compiler reads
// it" asks for that, another one of the file's machine is asked.
//
// Its tab is one the assembly's linking knows (AsmTab): a line in it and the
// file's line it is of are lit together, and it is made again as the file
// is saved.
#include "appexpand.hpp"

#include <algorithm>
#include <cstdio>
#include <random>
#include <utility>

#include "asmtab.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "ir.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "shell.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& path) { return std::string(path_base(path)); }
std::string writing(const std::string& path) { return "Writing out " + leaf(path) + "\xE2\x80\xA6"; }

std::vector<const IrAdapter*> trees() {
    std::vector<const IrAdapter*> out;
    for (const CxxReader* r : cxx_readers()) out.push_back(ir_adapter(r->ir));
    return out;
}

}  // namespace

struct ExpandFeature::Work {
    u64 tab = 0;
    const CxxReader* by = nullptr;
    std::string path, host, file;       // (file: its path on its machine)
    std::vector<std::string> compile;   // the compiler and the file's options, not asked for anything yet
    std::string dir;                    // the folder it is run in, there
    std::unique_ptr<CxxExpansion> made;
};

ExpandFeature::Shown* ExpandFeature::of(u64 tab) {
    for (Shown& s : all_)
        if (s.tab == tab) return &s;
    return nullptr;
}

// The one the tab in front is of: itself, or its file's.
ExpandFeature::Shown* ExpandFeature::front() {
    const u64 id = docs_.front_doc() ? docs_.front_doc()->id : 0;
    for (Shown& s : all_)
        if (id && (s.tab == id || s.source == id) && panels_.tab_open(s.tab)) return &s;
    return nullptr;
}

void ExpandFeature::open(Compile compile) {
    Doc* const d = docs_.front_doc();
    if (!d) return;
    std::erase_if(all_, [&](const Shown& s) { return !panels_.tab_open(s.tab); });
    if (Shown* const s = front()) {
        Pane* const editing = input_.keys_split();
        layout_.tab_shown_there(s->tab);
        input_.keys_back(editing);
        return ask(*s);
    }
    const std::string lang = docs_.doc_language(*d);
    if (d->read_only || !d->has_own_text() || lang != "cpp")
        return status_.notify(lang == "c" ? "C has nothing left unsaid that C++ would write out: this is for C++ files" : "Not a C++ file");
    if (d->ed.path.empty()) return status_.notify("What the compiler reads is the file on disk: save it first");
    Shown& s = all_.emplace_back();
    s.source = d->id;
    s.path = full_path(d->ed.path);
    s.compile = std::move(compile);
    Pane* const editing = input_.keys_split();
    Pane* into = layout_.split_beside(editing);
    layout_.split_lend(into ? into : editing);
    Doc* const tab = docs_.new_doc();
    tab->title = "Written out: " + leaf(s.path);
    tab->read_only = true;
    tab->lang = lang;
    tab->asmv = std::make_shared<AsmTab>();
    tab->asmv->source = s.source;
    tab->asmv->path = s.path;
    tab->asmv->kind = AsmKind::kPreprocessed;
    s.tab = tab->id;
    tab->asmv->remake = [this, id = s.tab] {
        if (Shown* const x = of(id)) ask(*x);
    };
    docs_.show_doc(s.tab);
    input_.keys_back(editing);
    ask(s);
}

void ExpandFeature::other() {
    Shown* const s = front();
    if (!s) return status_.notify("No C++ written out here: Show the C++ written out plainly beside the file first");
    if (s->asking) return status_.notify("It is still being written out");
    const auto at = std::ranges::find(s->can, s->by);
    if (s->can.size() < 2 || at == s->can.end()) {
        std::string need;
        for (const CxxReader* r : cxx_readers())
            if (r != s->by) need += (need.empty() ? "" : ", ") + not_installed_quiet(ir_adapter(r->ir)->maker, {});
        return status_.notify("No other compiler that can be read: " + need);
    }
    s->by = at + 1 == s->can.end() ? s->can.front() : at[1];
    ask(*s);
}

void ExpandFeature::ask(Shown& s) {
    if (s.asking) return void(s.again = true);
    s.asking = true;
    s.again = false;
    if (Doc* const d = docs_.find_doc(s.tab); d && d->asmv) d->asmv->asking = true;
    status_.notify(writing(s.path));
    s.compile(s.path, [this, id = s.tab](FileCompile c) {
        Shown* const x = of(id);
        if (!x) return;
        if (!c.found || c.command.empty()) return failed(*x, "No compiler command for this file.");
        look(*x, std::move(c));
    });
}

// Which of the compilers that can be read are on the file's machine.
void ExpandFeature::look(Shown& s, FileCompile c) {
    std::string host, there;
    const std::string file = split_remote(s.path, &host, &there) ? there : s.path;
    std::vector<std::string> command = ir_look_command(trees(), c.command, c.own);
    const std::string dir = c.dir;
    tasks_.host_run(host, std::move(command), dir, [this, id = s.tab, host, file, c = std::move(c)](int code, const std::string& out, const std::string& err) {
        Shown* const x = of(id);
        if (!x) return;
        if (code < 0) return failed(*x, err.empty() ? "The compiler could not be run." : err);
        x->can.clear();
        const CxxReader* own = nullptr;
        std::string makers;
        for (const CxxReader* r : cxx_readers()) {
            const IrAdapter& ir = *ir_adapter(r->ir);
            makers += (makers.empty() ? "" : " or ") + ir.maker;
            const std::vector<std::string> words = ir_compiler(ir, c.command, out, c.own);
            if (words.empty()) continue;
            x->can.push_back(r);
            if (!own && words[0] == c.command[0]) own = r;
        }
        if (x->can.empty()) return failed(*x, not_installed(makers, host) + ".\nThe file is written out as one of them reads it: with one there, saving the file shows it here.");
        if (!std::ranges::contains(x->can, x->by)) x->by = own ? own : x->can.front();
        auto w = std::make_shared<Work>();
        w->tab = id, w->by = x->by, w->path = x->path, w->host = host, w->file = file, w->dir = c.dir;
        w->compile = ir_compiler(*ir_adapter(x->by->ir), c.command, out, c.own);
        const std::string note = c.note(w->compile[0]);
        if (Doc* const tab = docs_.find_doc(id)) tab->title = "Written out: " + leaf(x->path) + (note.empty() ? "" : " (" + note + ")");
        w->compile.insert(w->compile.end(), c.extra.begin(), c.extra.end());
        dump(*x, std::move(w));
    });
}

// Its syntax tree, and the text written from that, on a worker.
void ExpandFeature::dump(Shown&, std::shared_ptr<Work> w) {
    std::vector<std::string> command = w->by->command(w->compile);
    const std::string host = w->host, dir = w->dir;
    tasks_.host_run(host, std::move(command), dir, [this, w = std::move(w)](int code, const std::string& out, const std::string& err) {
        Shown* const x = of(w->tab);
        if (!x) return;
        if (code != 0) {
            const size_t error = err.find("error:"), line = error == std::string::npos ? error : err.rfind('\n', error);
            const std::string said = line == std::string::npos ? err : err.substr(line + 1);
            return failed(*x, said.empty() ? code < 0 ? "The compiler could not be run." : "The compiler failed." : "The file does not compile:\n" + said);
        }
        tasks_.job([this, w, out](std::stop_token) -> std::function<void()> {
            std::string source;
            const bool there = fs_read(w->path, &source, 64u << 20);
            if (there) {
                const SourceCode code_of(source);
                CxxFacts facts = w->by->read(out, w->file, code_of);
                w->made = std::make_unique<CxxExpansion>(leaf(w->path), w->by->name, source, std::move(facts));
            }
            return [this, w] {
                Shown* const y = of(w->tab);
                if (!y) return;
                if (!w->made) return failed(*y, "The file could not be read.");
                show(*y, *w);
                check(w);
            };
        });
    }, true);  // (a tree is of every header too: more than 100 MB of it, with a few of the standard library's)
}

// Compiled again with the same command, what does not compile taken back, until it all does.
void ExpandFeature::check(std::shared_ptr<Work> w) {
    tasks_.job([this, w = std::move(w)](std::stop_token) -> std::function<void()> {
        const std::string prefix = w->host.empty() ? std::string() : remote_prefix(w->host);
        std::string dir = cache_dir() + "/expand";
        if (!w->host.empty()) {
            dir = private_tmp_on(prefix + "/");
            if (dir.empty()) return [this, w] { checked(w, false); };  // (not connected)
            dir.erase(0, prefix.size());
        }
        std::random_device random;
        char name[40];
        std::snprintf(name, sizeof name, "/blit-%08x%08x-", static_cast<unsigned>(random()), static_cast<unsigned>(random()));
        const std::string copy = dir + name + leaf(w->path);
        std::string err;
        const bool there = fs_mkdirs(prefix + dir, &err) && fs_write(prefix + copy, w->made->text(), &err);
        return [this, w, copy, there] {
            if (!there) return checked(w, false);
            // (Run as the dump was, so by the same compiler; the copy gone with it.)
            const std::string command = sh_join(cxx_check_command(*w->by, w->compile, w->file, copy)) + "; s=$?; rm -f " + sh_word(copy) + "; exit $s";
            tasks_.host_run(w->host, {"/bin/sh", "-c", command}, w->dir, [this, w, copy](int code, const std::string&, const std::string& said) {
                if (code == 0 || code < 0 || !of(w->tab)) return checked(w, code == 0);
                tasks_.job([this, w, copy, said](std::stop_token) -> std::function<void()> {
                    const std::vector<std::pair<u32, u32>> errors = cxx_error_places(said, copy);
                    const bool again = !errors.empty() && w->made->retreat(errors);
                    return [this, w, again] { again ? check(w) : checked(w, false); };
                });
            });
        };
    });
}

void ExpandFeature::checked(const std::shared_ptr<Work>& w, bool compiles) {
    w->made->compiled(compiles);
    if (Shown* const x = of(w->tab)) show(*x, *w), ended(*x);
}

void ExpandFeature::show(Shown& s, const Work& w) {
    Doc* const tab = docs_.find_doc(s.tab);
    if (!tab || !tab->asmv) return;
    tab->asmv->line = w.made->lines();
    const std::string lang = tab->lang;
    panels_.view_fill(s.tab, w.made->text(), {0}, {0}, -1, 0);
    tab->marks.reset();  // (coloured as C++, not by marks of its own)
    code_.set_language(*tab, lang);
}

void ExpandFeature::ended(Shown& s) {
    s.asking = false;
    status_.unnotify(writing(s.path));
    if (Doc* const d = docs_.find_doc(s.tab); d && d->asmv) d->asmv->asking = false;
    if (std::exchange(s.again, false)) ask(s);
}

void ExpandFeature::failed(Shown& s, const std::string& why) {
    if (Doc* const d = docs_.find_doc(s.tab); d && d->asmv) {
        d->asmv->line.clear();
        panels_.view_fill(s.tab, why, {0}, {4}, 0, 0);
    }
    ended(s);
}

}  // namespace blit
