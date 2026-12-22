// Compiler definition files, as LLVM's TableGen and GCC's machine
// descriptions: from an entry to the code its compiler's build generated
// from it and back, what an entry expands to, and the definition of a name
// in one. What is asked of them, and what each kind is like, is
// compdefsask.hpp's and compdefs.hpp's; here it is asked on a worker, and
// the answer gone to or listed.
#include "appcompdefs.hpp"

#include <cstdlib>

#include "compdefsask.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr size_t kMostHits = 500;     // of an entry's generated code, listed
constexpr size_t kMostRecords = 300;  // of what it expands to

std::string all_text(const Doc& d) { return d.ed.buf.text(0, d.ed.buf.size()); }

}  // namespace

// The question the file in front asks: false if it is no definition file
// (nor, with generated_too, code generated from one), the user told if `say`.
bool CompDefsFeature::ask(DefAsk* a, u64 at, bool generated_too, bool say) {
    const Doc* d = docs_.front_doc();
    const std::string path = docs_.front_file();
    a->format = d && !path.empty() ? def_format_of(docs_.front_language()) : nullptr;
    if (!a->format && generated_too && d && !path.empty() && !is_remote(path)) a->format = def_generated_by(path, d->ed.buf.text(0, std::min<u64>(d->ed.buf.size(), 1024)));
    if (!a->format) {
        std::string kinds;
        for (const DefFormat* f : def_formats()) kinds += (kinds.empty() ? "" : ", ") + std::string(f->name) + " (" + std::string(f->ending) + ")";
        if (say) status_.notify(std::string("Not a compiler definition file") + (generated_too ? ", nor code generated from one: " : ": ") + kinds, 1);
        return false;
    }
    if (is_remote(path)) {
        if (say) status_.notify("Compiler definitions are read on this machine: open blit there, or a copy here", 1);
        return false;
    }
    a->path = path;
    a->text = all_text(*d);
    at = std::min<u64>(at == ~0ull ? d->ed.cursor() : at, a->text.size());
    a->line = static_cast<u32>(d->ed.buf.line_of(at));
    a->col = static_cast<u32>(at - d->ed.buf.line_start(a->line));
    for (const Doc* o : docs_.open_docs())
        if (o != d && !o->ed.path.empty() && o->ed.modified() && std::string_view(o->ed.path).ends_with(a->format->ending)) a->open[full_path(o->ed.path)] = all_text(*o);
    const std::string* root = workspace_.open_folder();
    const char* home = std::getenv("HOME");
    for (const std::string& b : workspace_.config().compiler_builds) {
        if (b.empty() || is_remote(b)) continue;
        if ((b == "~" || b.starts_with("~/")) && home) a->builds.push_back(home + b.substr(1));
        else if (b[0] == '/') a->builds.push_back(b);
        else if (root && !is_remote(*root)) a->builds.push_back(*root + "/" + b);
    }
    return true;
}

bool CompDefsFeature::newest(u64 n) {
    if (n != asked_) return false;
    told_ = n;
    return true;
}

// One place gone to, several listed.
void CompDefsFeature::answered(const DefAnswer& r, const std::string& what) {
    if (r.rows.empty()) return status_.notify(r.problem, 1);
    auto go = [this, rows = r.rows](int i) {
        if (i < 0 || static_cast<size_t>(i) >= rows.size()) return;
        const DefRow& at = rows[static_cast<size_t>(i)];
        docs_.go_to(at.path, at.line + 1, at.col + 1);
    };
    if (r.rows.size() == 1) {
        go(0);
        if (!r.note.empty()) status_.notify(r.note);
        return;
    }
    std::vector<std::string> items, notes;
    for (const DefRow& at : r.rows) items.push_back(at.text), notes.push_back(at.where);
    status_.choose(what, std::move(items), std::move(go));
    status_.find_notes(std::move(notes));
    std::string foot = r.more ? "The first " + std::to_string(r.rows.size()) + " of " + std::to_string(r.rows.size() + r.more) : std::string();
    if (!r.note.empty()) foot += (foot.empty() ? "" : ". ") + r.note;
    if (!foot.empty()) status_.find_ask_footer(foot, true);
}

void CompDefsFeature::go() {
    DefAsk a;
    if (!ask(&a, ~0ull, true, true)) return;
    const u64 n = ++asked_;
    tasks_.job([this, a = std::move(a), n](std::stop_token stop) -> std::function<void()> {
        const bool back = def_generated_by(a.path, a.text) == a.format;
        DefAnswer r = back ? def_source(a, stop) : def_generated_code(a, kMostHits, stop);
        return [this, r = std::move(r), n, back] {
            if (newest(n)) answered(r, back ? r.title + ": the definition" : "Generated from " + r.title);
        };
    });
}

bool CompDefsFeature::definition(u64 at) {
    DefAsk a;
    if (!def_format_of(docs_.front_language())) return false;
    if (!ask(&a, at, false, true)) return true;
    const u64 n = ++asked_;
    tasks_.job([this, a = std::move(a), n](std::stop_token stop) -> std::function<void()> {
        return [this, r = def_definition(a, stop), n] {
            if (newest(n)) answered(r, r.title + ": the definition");
        };
    });
    return true;
}

void CompDefsFeature::find() {
    DefAsk a;
    if (!ask(&a, ~0ull, true, true)) return;
    const u64 n = ++asked_;
    tasks_.job([this, a = std::move(a), n](std::stop_token stop) -> std::function<void()> {
        return [this, r = def_entries(a, stop), n] {
            if (newest(n)) answered(r, "Definitions that go with " + r.title);
        };
    });
}

// Written as a file of blit's cache, its first line where the entry is: so
// it has its kind's colours, and what is asked in it is asked of the entry.
void CompDefsFeature::expand() {
    DefAsk a;
    if (!ask(&a, ~0ull, false, true)) return;
    const u64 n = ++asked_;
    if (a.format->tool) status_.notify("Expanding it with " + a.format->tool->names[0] + "\xE2\x80\xA6");
    tasks_.job([this, a = std::move(a), n](std::stop_token stop) -> std::function<void()> {
        DefExpansion e = def_expansion(a, kMostRecords, stop);
        const std::string path = cache_dir() + "/compdefs/" + e.name;
        if (e.problem.empty())
            if (std::string err; !fs_mkdirs(parent_of(path), &err) || !fs_write(path, e.text, &err)) e.problem = "Cannot write " + path + ": " + err;
        return [this, e = std::move(e), path, n] {
            if (!newest(n)) return;
            if (!e.missing.empty()) return status_.notify(not_installed(e.missing, "") + " (" + e.problem + ")", 1);
            if (!e.problem.empty()) return status_.notify(e.problem, 1);
            for (Doc* d : docs_.open_docs())  // (expanded before, and still open)
                if (d->ed.path == path) docs_.reread_text(d->id, e.text);
            docs_.go_to(path, 1, 1);
            status_.notify(e.title);
        };
    });
}

}  // namespace blit
