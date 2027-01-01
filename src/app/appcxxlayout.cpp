// "Show the coroutine's frame", "Show the class's virtual tables", "Show
// what exceptions add to each function": the front file compiled with its
// own command, on its own machine, to an object that is read (cxxobject.hpp),
// and what was asked of it shown as a table. Enter on a row goes to its line
// in the source; on a row of a list of coroutines or classes, shows that one.
#include "appcxxlayout.hpp"

#include <algorithm>
#include <utility>

#include "doc.hpp"
#include "fsio.hpp"
#include "ir.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "signatures.hpp"
#include "strutil.hpp"
#include "table.hpp"

namespace blit {

namespace {

std::string leaf(const std::string& p) { return std::string(path_base(p)); }

bool word_byte(char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || static_cast<u8>(c) >= 0x80; }

// The class whose name is at a place in a file, else the one it is in, or
// in a member function of ("ns::Shape"; "": none).
std::string class_at(const std::string& text, size_t at) {
    const SigFile f = sig_read(text);
    size_t from = std::min(at, text.size()), to = from;
    while (from > 0 && word_byte(text[from - 1])) --from;
    while (to < text.size() && word_byte(text[to])) ++to;
    const std::string word = text.substr(from, to - from);
    std::string in;
    size_t least = ~size_t{0};
    const auto around = [&](const SigRange& r, const std::string& name) {
        if (at >= r.a && at <= r.b && r.b - r.a < least) least = static_cast<size_t>(r.b - r.a), in = name;
    };
    for (const SigScope& s : f.scopes)
        if (s.is_class && !s.nameless) around(s.inside, s.name);
    if (!word.empty()) {
        std::string best;
        for (const std::string& t : f.types)
            // (Of two so called, the one nearer the place: it shares more of its scope.)
            if ((t == word || t.ends_with("::" + word)) && (best.empty() || in.starts_with(t.substr(0, t.size() - word.size())))) best = t;
        if (!best.empty()) return best;
    }
    for (const Signature& s : f.sigs)
        if (s.defined && !s.in_class && f.types.contains(s.scope)) around(s.all, s.scope);
    return in;
}

const char* doing(CxxLayout what) {
    switch (what) {
    case CxxLayout::kFrames: return "Reading the coroutines' frames";
    case CxxLayout::kTables: return "Reading the virtual tables";
    case CxxLayout::kExceptions: break;
    }
    return "Reading what exceptions add";
}

}  // namespace

void CxxLayoutFeature::show(CxxLayout what, const Compile& compile) {
    Doc* const d = docs_.front_doc();
    if (!d) return;
    const std::string lang = docs_.doc_language(*d);
    if (d->ed.path.empty() || !d->has_own_text() || lang != "cpp") return status_.notify("This is of a C++ file: open one, and save it", 1);
    if (docs_.front_modified()) status_.notify("The file as it was last saved is what is compiled");
    const std::string path = full_path(d->ed.path);
    std::string host, there;
    CxxAsk ask;
    ask.what = what;
    ask.file = split_remote(path, &host, &there) ? there : path;
    const u64 cursor = d->ed.cursor();
    const u32 line = static_cast<u32>(d->ed.buf.line_of(cursor) + 1);
    if (what == CxxLayout::kTables) ask.type = class_at(d->ed.buf.text(0, d->ed.buf.size()), static_cast<size_t>(cursor));
    busy_ = true;
    status_.notify(std::string(doing(what)) + " in " + leaf(path) + "\xE2\x80\xA6");
    compile(path, [this, ask = std::move(ask), host, line, id = ++asked_](FileCompile c) mutable {
        if (id != asked_) return;
        ask.source = c.source.empty() ? ask.file : c.source;
        const std::string note = c.command.empty() ? std::string() : c.note(c.command[0]);
        ask.command = std::move(c.command);
        ask.command.insert(ask.command.end(), c.extra.begin(), c.extra.end());
        compiled(std::move(ask), host, c.dir, line, note);
    });
}

void CxxLayoutFeature::compiled(CxxAsk ask, const std::string& host, const std::string& dir, u32 line, const std::string& note) {
    std::vector<std::string> command = cxx_object_command(ask);
    const std::vector<std::string> words = without_launcher(ask.command);
    if (command.empty() || words.empty()) return busy_ = false, status_.notify("No compiler command for " + leaf(ask.file), 1);
    tasks_.host_run(host, std::move(command), dir, [this, ask = std::move(ask), host, line, note, compiler = words[0], id = asked_](int code, const std::string& out, const std::string& err) {
        if (id != asked_) return;
        const CxxObject object = cxx_object_read(out);
        if (object.bytes.empty() && (code < 0 || !shell_not_found(object.errors).empty())) {
            busy_ = false;
            last_ = code < 0 ? "The compiler could not be run" : not_installed(compiler, host);
            return status_.notify(last_, 1, code < 0 ? err : object.errors);
        }
        tasks_.job([this, ask, object, host, line, note, id](std::stop_token stop) -> std::function<void()> {
            auto shown = std::make_shared<const CxxShown>(cxx_layout(ask, object, line, stop));
            return [this, shown, host, note, id, errors = object.errors] {
                if (id != asked_) return;
                busy_ = false;
                if (!shown->table.none.empty()) return last_ = shown->table.none, status_.notify(last_, 1, errors);
                open(shown, shown->table, host, note);
            };
        });
    }, true);
}

void CxxLayoutFeature::open(const std::shared_ptr<const CxxShown>& shown, const CxxTable& t, const std::string& host, const std::string& note) {
    const std::string title = t.title + (note.empty() ? "" : " (" + note + ")");
    last_ = title + "\n" + t.said + "\n" + t.tsv;
    const bool list = &t == &shown->table && !shown->each.empty() && std::ranges::find(shown->each, t.title, &CxxTable::title) == shown->each.end();
    views_.open_table(
        title,
        [tsv = t.tsv](std::stop_token stop, std::function<void()>, std::string* why) -> std::unique_ptr<TableSource> { return CsvSource::from_bytes(tsv, "layout.tsv", stop, [](u64, u64) {}, why); },
        [this, shown, host, note, list, go = t.go](const std::string& cell) {
            const auto row = std::ranges::find(go, cell, &CxxTable::Go::cell);
            if (row == go.end()) return;
            if (list)
                for (const CxxTable& e : shown->each)
                    if (e.title.ends_with(": " + cell)) return open(shown, e, host, note);
            if (!row->line || row->path.empty()) return status_.notify("The compiler's own: no line of the source has it");
            docs_.go_to(host.empty() ? row->path : remote_path(host, row->path), row->line, 1);
        });
    status_.notify(t.said);
}

std::string CxxLayoutFeature::dump() const { return last_; }

}  // namespace blit
