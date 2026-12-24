// Requirements in the app (appreqtrace.hpp): those of the notes for the
// project worked in, and of its own Markdown files, held against its code
// on a worker, and shown as a report, or as a list of places.
#include "appreqtrace.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <set>
#include <utility>

#include "appnotes.hpp"
#include "archmodel.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "mainqueue.hpp"
#include "notemd.hpp"
#include "notesall.hpp"
#include "notesindex.hpp"
#include "notetemplate.hpp"
#include "remote.hpp"
#include "reqtrace.hpp"
#include "strutil.hpp"
#include "syntax.hpp"

namespace blit {

namespace {

constexpr int kDeepest = 24;
constexpr size_t kMostFiles = 100'000;
constexpr u64 kLargest = 2u << 20;

std::string home() {
    const char* h = std::getenv("HOME");
    return h ? h : "";
}

// The project's files, from its folder; what others wrote left out.
void files_of(const std::string& root, const std::string& rel, int depth, const std::stop_token& stop, std::vector<std::string>* out) {
    if (depth > kDeepest || stop.stop_requested()) return;
    for (const FsEntry& e : fs_list(rel.empty() ? root : root + "/" + rel)) {
        if (out->size() >= kMostFiles) return;
        std::string at = rel.empty() ? e.name : rel + "/" + e.name;
        if (!e.dir) out->push_back(std::move(at));
        else if (!arch_skips(e.name) && e.name != "third_party" && e.name != "vendor" && e.name != "extern") files_of(root, at, depth + 1, stop, out);
    }
}

}  // namespace

// The folder whose code is meant: the one open; in the Notes window, the one
// the note in front says it is for.
std::string ReqTraceFeature::project(std::string* why) const {
    if (!notes_.own_window()) {
        const std::string* root = workspace_.open_folder();
        if (root && !is_remote(*root)) return *root;
        *why = root ? "Requirements are traced in a project on this machine" : "Open the project first: its code is looked through for the requirements";
        return {};
    }
    const Doc* d = docs_.front_doc();
    if (d && note_file(docs_.front_path()))
        for (std::string code : note_read(d->ed.buf.text(0, d->ed.buf.size())).front.code) {
            if (code.starts_with("~/")) code = home() + code.substr(1);
            while (code.size() > 1 && code.ends_with('/')) code.pop_back();
            if (code.starts_with('/') && fs_kind(code) == 2) return code;
        }
    *why = "Which project? The note's front matter says it with its folder, code: ~/Dev/uart";
    return {};
}

void ReqTraceFeature::gather(const std::string& root, std::function<void(const ReqTrace&)> then) {
    // (No notes folder: the project's own files may have some.)
    NotesIndex* ix = fs_kind(notes_.folder()) == 2 ? notes_.index() : nullptr;
    if (!ix) return read(root, {}, std::move(then));
    ++under_way_;
    ix->read([this, root, then, main = tasks_.main_queue().handle()] {
        main.post([this, root, then, main] {
            NotesIndex* now = fs_kind(notes_.folder()) == 2 ? notes_.index() : nullptr;
            if (!now) return --under_way_, read(root, {}, then);
            now->look_up([this, root, then, main, folders = now->folders()](NotesAll* db) {
                std::vector<Requirement> written;
                for (const NoteCoded& n : db ? db->coded() : std::vector<NoteCoded>()) {
                    if (note_is_template(folders.inner(n.path)) || std::ranges::none_of(n.code, [&](const std::string& c) { return req_code_is(c, root, home()); })) continue;
                    std::ranges::move(req_read(folders.whole(n.path), n.requirements), std::back_inserter(written));
                }
                main.post([this, root, then, written = std::move(written)]() mutable {
                    --under_way_;
                    read(root, std::move(written), then);
                });
            });
        });
    });
}

void ReqTraceFeature::read(const std::string& root, std::vector<Requirement> written, std::function<void(const ReqTrace&)> then) {
    ++under_way_;
    tasks_.job([this, root, written = std::move(written), then = std::move(then), own = workspace_.config().grammars](std::stop_token stop) mutable -> std::function<void()> {
        std::vector<std::string> files;
        files_of(root, {}, 0, stop, &files);
        std::string text;
        std::set<std::string> have, prefixes;
        for (const Requirement& r : written) have.insert(full_path(r.path));
        for (const std::string& f : files)
            if (note_file(f) && !have.contains(root + "/" + f) && fs_read(root + "/" + f, &text, kLargest) && text.contains('^'))
                std::ranges::move(req_read(root + "/" + f, note_read(text).blocks), std::back_inserter(written));
        for (const Requirement& r : written) prefixes.insert(req_prefix(r.id));
        std::vector<ReqCite> cites;
        for (const std::string& f : files) {
            if (prefixes.empty() || stop.stop_requested()) break;
            if (note_file(f) || !fs_read(root + "/" + f, &text, kLargest)) continue;
            const std::string_view first = std::string_view(text).substr(0, std::min<size_t>(text.find('\n'), 200));
            const std::string lang = Syntax::language_for(f, first, own);
            if (!lang.empty()) std::ranges::move(req_cites(f, lang, text, prefixes), std::back_inserter(cites));
        }
        return [this, then, t = std::make_shared<const ReqTrace>(req_trace(std::move(written), std::move(cites)))] {
            --under_way_;
            then(*t);
        };
    });
}

std::string ReqTraceFeature::none_said(const std::string& root) const {
    return "No requirements for " + std::string(path_base(root)) + " yet: a line of its Markdown files that ends in ^REQ-1 is one, as is one of a note with code: " + std::string(path_base(root)) + " in its front matter";
}

void ReqTraceFeature::show() {
    std::string why;
    const std::string root = project(&why);
    if (root.empty()) return status_.notify(why, 1);
    status_.notify("Looking for the requirements\xE2\x80\xA6");
    gather(root, [this, root](const ReqTrace& t) {
        if (t.all.empty()) return status_.notify(none_said(root), 1);
        const std::string dir = project_state(root, "requirements"), path = dir + "/requirements.md", text = req_report(t, std::string(path_base(root)), root);
        std::string err;
        if (!fs_mkdirs(dir, &err) || !fs_write(path, text, &err)) return status_.notify("Could not write " + path + ": " + err, 1);
        shown_ = path, shown_root_ = root;
        if (panels_.open_report(path, nullptr)) status_.notify(req_sum(t));
    });
}

void ReqTraceFeature::saved(const std::string& path) {
    if (shown_.empty() || path == shown_ || !docs_.is_open(shown_)) return;
    if (!note_file(path) && !path.starts_with(shown_root_ + "/")) return;
    if (again_) return void(more_ = true);
    again_ = true;
    gather(shown_root_, [this](const ReqTrace& t) {
        again_ = false;
        const std::string text = req_report(t, std::string(path_base(shown_root_)), shown_root_);
        std::string err, was;
        if ((!fs_read(shown_, &was) || was != text) && fs_write(shown_, text, &err)) panels_.report_written(shown_, text);
        if (std::exchange(more_, false)) saved(shown_root_ + "/");
    });
}

// The requirement at the cursor: named there or on its line, or the one a
// note's block the cursor is in is.
std::string ReqTraceFeature::named_here() const {
    const Doc* d = docs_.front_doc();
    if (!d) return {};
    const u64 at = d->ed.cursor(), line = d->ed.buf.line_of(at), start = d->ed.buf.line_start(line);
    if (std::string id = req_at(d->ed.buf.text(start, std::min<u64>(d->ed.line_end(line) - start, 20'000)), at - start); !id.empty()) return id;
    NoteBlock b;
    if (note_file(docs_.front_path()) && note_block_around(d->ed.buf.text(0, d->ed.buf.size()), static_cast<u32>(line), &b) && note_requirement(b.id)) return b.id;
    return {};
}

void ReqTraceFeature::go() {
    const std::string id = named_here();
    if (id.empty()) return status_.notify("No requirement is named here (REQ-7)", 1);
    std::string why;
    const std::string root = project(&why);
    if (root.empty()) return status_.notify(why, 1);
    gather(root, [this, root, id](const ReqTrace& t) {
        if (t.all.empty()) return status_.notify(none_said(root), 1);
        const auto it = std::ranges::find(t.all, id, &Requirement::id);
        if (it == t.all.end()) return status_.notify("No note has the requirement " + id, 1);
        docs_.open_at(it->path, it->line, 0);
    });
}

void ReqTraceFeature::cited() {
    const std::string id = named_here();
    if (id.empty()) return status_.notify("No requirement is named here (REQ-7)", 1);
    std::string why;
    const std::string root = project(&why);
    if (root.empty()) return status_.notify(why, 1);
    gather(root, [this, root, id](const ReqTrace& t) {
        const auto it = std::ranges::find(t.all, id, &Requirement::id);
        if (it == t.all.end()) return status_.notify(t.all.empty() ? none_said(root) : "No note has the requirement " + id, 1);
        std::vector<ResultHit> hits;
        for (const std::vector<ReqCite>* cites : {&it->tests, &it->code})
            for (const ReqCite& c : *cites) {
                ResultHit h;
                h.path = root + "/" + c.path;
                h.line = c.line, h.col = c.col, h.len = static_cast<u32>(id.size());
                h.label = c.test ? "in a test" : "in the code";
                hits.push_back(std::move(h));
            }
        if (hits.empty()) return status_.notify("No code or test cites " + id + " yet");
        views_.results_show("The code that cites " + id, std::move(hits));
    });
}

}  // namespace blit
