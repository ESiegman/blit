// MATLAB files' own help as they are written (appmatlabcode.hpp).
//
// The checker is MATLAB's (mlcheck.hpp): the `mlint` program of the MATLAB
// blit finds, which starts in a moment and needs no MATLAB running, given
// the text as it is typed (in a file of its own, unless the saved one is the
// same). Where a MATLAB has no such program, and for a project on another
// machine, the command asks the MATLAB kept at its prompt; nothing is asked
// of that one by itself. A file a language server checks (MathWorks' own
// says the same messages) is left to it.
//
// Calls are read from the project's own files (mlargs.hpp), listed off the
// main thread and read again a while after, those open as they are now.
#include "appmatlabcode.hpp"

#include <unistd.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <system_error>
#include <utility>

#include "appmatlabcheck.hpp"
#include "buildscan.hpp"
#include "config.hpp"
#include "doc.hpp"
#include "fsio.hpp"
#include "look.hpp"
#include "lsp.hpp"
#include "matlab.hpp"
#include "matlabsession.hpp"
#include "paths.hpp"
#include "process.hpp"
#include "remote.hpp"
#include "render.hpp"
#include "strutil.hpp"
#include "textbox.hpp"

namespace blit {

namespace {

constexpr u64 kTextMost = 2u << 20;            // a file checked and read
constexpr u64 kPause = 400'000'000;            // typing paused: checked
constexpr u64 kReadAgain = 60'000'000'000;     // the project's files listed again, when a call is asked about anyway
constexpr size_t kFilesMost = 5000;
constexpr u32 kViewsMost = 16;
constexpr int kCheckMs = 30'000;

std::string leaf(const std::string& path) { return std::string(path_base(path)); }

// The checker's program of a MATLAB ("" for none).
std::string checker_of(const std::string& root) {
    for (const std::string& p : matlab_check_programs(root))
        if (is_program(p)) return p;
    return {};
}

// What it prints about a text. `saved`: the file has that text itself.
std::string run_checker(const std::string& program, const std::string& path, const std::string& text, bool saved, std::string* why, const std::stop_token& stop) {
    std::error_code ec;
    std::string dir, file = path;
    if (!saved) {  // (its name kept: a function's file is checked against it)
        dir = std::filesystem::temp_directory_path(ec).string() + "/blit-check-XXXXXX";
        if (ec || !::mkdtemp(dir.data())) return *why = "cannot make a folder to check it in", std::string();
        file = dir + "/" + (path.empty() ? "untitled.m" : leaf(path));
        std::string err;
        if (!fs_write(file, text, &err)) *why = "cannot write " + file + ": " + err;
    }
    std::string out;
    if (why->empty()) {
        ProcessSpec spec;
        spec.argv = matlab_check_argv(program, file);
        spec.err = Stdio::kOut;  // (where it writes them)
        spec.group = true;
        const int status = process_run(spec, &out, kCheckMs, stop);
        if (status < 0) *why = status == kProcessKilled ? "the checker took too long" : "the checker did not start";
        else if (status > 0 && matlab_check_read(out, text).empty()) *why = out.empty() ? "the checker ended with " + std::to_string(status) : out;
    }
    if (!dir.empty()) std::filesystem::remove_all(dir, ec);
    return out;
}

}  // namespace

bool MatlabCodeFeature::matlab_doc(const Doc* d) const {
    return d && !d->read_only && !d->loading && d->has_own_text() && d->ed.buf.size() <= kTextMost && docs_.doc_language(*d) == "matlab";
}

bool MatlabCodeFeature::served(const Doc& d) const { return code_.language_servers().is_open(d.id); }

// ---------------------------------------------------------------- the checker

void MatlabCodeFeature::check() {
    if (const Doc* d = docs_.front_doc(); matlab_doc(d)) look(*d, After::kProblems);
    else status_.notify("The file in front is not a MATLAB file", 1);
}

void MatlabCodeFeature::fix_all() {
    const Doc* d = docs_.front_doc();
    if (!matlab_doc(d)) return status_.notify("The file in front is not a MATLAB file", 1);
    const auto it = looks_.find(d->id);
    if (it == looks_.end() || !it->second.looked || it->second.revision != d->ed.revision()) return look(*d, After::kFix);
    size_t n = 0;
    const std::vector<TextChange> changes = matlab_fixes(it->second.found, {}, &n);
    if (!n) return status_.notify(it->second.found.empty() ? "MATLAB's checker has nothing to say of this file" : "MATLAB's checker has no fix for what it says of this file");
    if (change(changes)) status_.notify(std::to_string(n) + (n == 1 ? " fix" : " fixes") + " made in " + leaf(d->ed.path));
}

void MatlabCodeFeature::look(const Doc& d, After then) {
    const bool asked = then != After::kMarks;
    due_ns_ = 0;
    if (checking_) {  // (once what is under way has ended)
        if (asked) asked_ = then, asked_doc_ = d.id;
        else due_ns_ = now_ns() + kPause;
        return;
    }
    const std::string path = d.ed.path.empty() || is_remote(d.ed.path) ? d.ed.path : full_path(d.ed.path);
    const std::string root = is_remote(path) ? std::string() : matlab_root();
    std::string text = d.ed.buf.text(0, d.ed.buf.size());
    if (root.empty() || root == no_checker_) {
        if (!asked) return;
        if (root.empty() && !is_remote(path)) return status_.notify("MATLAB is not installed here: its checker says what is wrong, and writes the fixes", 1);
        // (The MATLAB kept at its prompt: that machine's, for a project on another.)
        checking_ = true;
        auto got = std::make_shared<std::pair<std::string, std::string>>();
        const std::string line = matlab_check_statement(text, path.empty() ? "untitled.m" : leaf(path));
        matlab_.matlab_eval(line, [this, got, doc = d.id, revision = d.ed.revision(), path, text = std::move(text), then](const MatlabSaid& e) {
            if (e.kind == MatlabSaid::kText) got->first += e.text;
            if (e.kind == MatlabSaid::kError) got->second = e.text.empty() ? "MATLAB could not check it" : e.text;
            if (e.kind != MatlabSaid::kEnd) return;
            if (e.status != 0 && got->second.empty()) got->second = "MATLAB did not finish checking it";
            said(doc, revision, path, text, got->first, got->second, then, true);
            next();
        });
        return;
    }
    checking_ = true;
    const bool saved = !path.empty() && !d.ed.modified();
    tasks_.job([this, root, doc = d.id, revision = d.ed.revision(), path, saved, text = std::move(text), then](std::stop_token stop) mutable -> std::function<void()> {
        const std::string program = checker_of(root);
        std::string why, output;
        if (!program.empty()) output = run_checker(program, path, text, saved, &why, stop);
        if (stop.stop_requested()) return {};
        return [this, root, none = program.empty(), doc, revision, path, text = std::move(text), output = std::move(output), why = std::move(why), then] {
            if (!none) {
                said(doc, revision, path, text, output, why, then);
                return next();
            }
            checking_ = false;
            no_checker_ = root;
            const Doc* now = docs_.find_doc(doc);
            if (now && then != After::kMarks) look(*now, then);
            next();
        };
    });
}

// What was asked for while the checker ran, now that it has ended.
void MatlabCodeFeature::next() {
    const After then = std::exchange(asked_, After::kMarks);
    const Doc* d = docs_.find_doc(asked_doc_);
    if (then != After::kMarks && matlab_doc(d)) look(*d, then);
}

void MatlabCodeFeature::said(u64 doc, u64 revision, const std::string& path, const std::string& text, const std::string& output, const std::string& why, After then, bool points) {
    checking_ = false;
    status_.redraw();
    if (!docs_.find_doc(doc)) return;
    if (!why.empty()) {
        if (then != After::kMarks) status_.notify("Not checked: " + why.substr(0, why.find('\n')), 1, why);
        return;
    }
    Look& l = looks_[doc];
    l.found = matlab_check_read(output, text, points);
    l.revision = revision, l.looked = true;
    if (then == After::kProblems || l.problems) tell(l, path, text);
    say(*docs_.find_doc(doc));
    if (then == After::kProblems) {
        const size_t n = l.found.size(), fixes = static_cast<size_t>(std::ranges::count_if(l.found, [](const MlFinding& f) { return !f.changes.empty(); }));
        std::string words = n ? std::to_string(n) + (n == 1 ? " message" : " messages") : std::string("nothing to say");
        if (fixes) words += ", " + std::to_string(fixes) + " with a fix";
        status_.notify("MATLAB's checker: " + words + " (" + leaf(path) + ")");
    }
    if (then != After::kFix) return;
    const Doc* f = docs_.front_doc();
    if (f && f->id == doc && f->ed.revision() == revision) fix_all();
}

// What MATLAB says of a file, as its messages are on show, passed on to
// blit's own checks. Where a language server checks the file that is what the
// server says, and what the checker does only when it was asked: a look begun
// before the server had the file may end after it.
void MatlabCodeFeature::say(const Doc& d) {
    MatlabSays says;
    const bool server = served(d);
    if (server) {
        const Lsp& lsp = code_.language_servers();
        const Doc* front = docs_.front_doc();
        if (!front || front->id != d.id || !lsp.diagnosed()) return;  // (not known yet: said once it is)
        for (const Diagnostic& s : lsp.diagnostics()) says.emplace_back(static_cast<u32>(d.ed.buf.line_of(s.start)) + 1, s.code);
    }
    if (const auto it = looks_.find(d.id); it != looks_.end() && it->second.looked && it->second.revision == d.ed.revision() && (!server || it->second.problems))
        for (const MlFinding& f : it->second.found) says.emplace_back(static_cast<u32>(f.line) + 1, f.id);
    checks_.said(d, std::move(says));
}

// Its messages in the Problems tab, in place of its last ones, the fixes
// with them.
void MatlabCodeFeature::tell(Look& l, const std::string& path, const std::string& text) {
    std::vector<BuildProblem> found;
    auto place = [&](u64 at, u32* line, u32* col) {
        const size_t i = std::min<size_t>(static_cast<size_t>(at), text.size()), nl = i ? text.rfind('\n', i - 1) : std::string::npos;
        *line = static_cast<u32>(std::count(text.begin(), text.begin() + static_cast<std::ptrdiff_t>(i), '\n')) + 1;
        *col = static_cast<u32>(i - (nl == std::string::npos ? 0 : nl + 1)) + 1;
    };
    for (const MlFinding& f : l.found) {
        BuildProblem p;
        p.path = path;
        place(f.from, &p.line, &p.col);
        p.severity = std::min<u8>(f.severity, 2);
        p.message = f.message;
        p.code = f.id;
        for (const TextChange& c : f.changes) {
            BuildFix& x = p.fixes.emplace_back();
            x.path = path, x.text = c.with;
            place(c.at, &x.l0, &x.c0);
            place(c.to, &x.l1, &x.c1);
        }
        found.push_back(std::move(p));
    }
    panels_.problems(&l.problems, "checkcode: " + leaf(path), found);
}

// Changes made to the file in front as one undo step, the cursor kept where it was.
bool MatlabCodeFeature::change(const std::vector<TextChange>& changes) {
    const Doc* d = docs_.front_doc();
    if (changes.empty() || !d) return false;
    const u64 cur = d->ed.cursor();
    i64 moved = 0;
    for (const TextChange& c : changes) {
        if (c.at > cur || (c.at == cur && c.to == cur)) break;
        if (c.to <= cur) moved += static_cast<i64>(c.with.size()) - static_cast<i64>(c.to - c.at);
        else moved += std::min<i64>(0, static_cast<i64>(c.with.size()) - static_cast<i64>(cur - c.at));
    }
    if (!docs_.front_changes(changes, {static_cast<u64>(static_cast<i64>(cur) + moved)})) return false;
    due_ns_ = now_ns();  // (checked again at once: a fix may leave another to make)
    return true;
}

std::vector<std::pair<std::string, std::string>> MatlabCodeFeature::actions() {
    std::vector<std::pair<std::string, std::string>> out;
    const Doc* d = docs_.front_doc();
    const auto it = d ? looks_.find(d->id) : looks_.end();
    if (it == looks_.end() || !matlab_doc(d) || served(*d) || it->second.revision != d->ed.revision()) return out;
    const std::vector<MlFinding>& found = it->second.found;
    const u64 line = d->ed.buf.line_of(d->ed.cursor()), cur = d->ed.cursor();
    std::vector<size_t> here;
    for (size_t i = 0; i < found.size(); ++i)
        if (found[i].line == line) here.push_back(i);
    // (The one the cursor is on first.)
    std::ranges::stable_partition(here, [&](size_t i) { return cur >= found[i].from && cur <= found[i].to; });
    std::vector<std::string> kinds;
    for (const size_t i : here) {
        if (!found[i].changes.empty()) out.emplace_back(found[i].fix + " (" + found[i].id + ")", "fix " + std::to_string(i));
        if (std::ranges::find(kinds, found[i].id) == kinds.end()) kinds.push_back(found[i].id);
    }
    for (const std::string& id : kinds) {
        size_t n = 0;
        matlab_fixes(found, id, &n);
        if (n > 1) out.emplace_back("Fix all " + std::to_string(n) + " " + id + " in the file", "every " + id);
    }
    for (const size_t i : here) {
        const std::string& id = found[i].id;
        const auto k = std::ranges::find(kinds, id);
        if (found[i].severity == 1 || k == kinds.end()) continue;  // (an error cannot be held back)
        kinds.erase(k);
        out.emplace_back("Hold back " + id + " on this line (%#ok)", "line " + std::to_string(line) + " " + id);
        out.emplace_back("Hold back " + id + " in this file (%#ok)", "file " + std::to_string(line) + " " + id);
    }
    return out;
}

void MatlabCodeFeature::run(std::string_view what) {
    const Doc* d = docs_.front_doc();
    const auto it = d ? looks_.find(d->id) : looks_.end();
    if (it == looks_.end()) return;
    if (it->second.revision != d->ed.revision()) return status_.notify("The file has changed since it was checked", 1);
    const std::vector<MlFinding>& found = it->second.found;
    const size_t space = what.find(' ');
    const std::string_view verb = what.substr(0, space);
    const std::string rest(space == std::string_view::npos ? std::string_view{} : what.substr(space + 1));
    if (verb == "fix") {
        const size_t i = static_cast<size_t>(std::strtoull(rest.c_str(), nullptr, 10));
        if (i < found.size()) change(found[i].changes);
    } else if (verb == "every") {
        change(matlab_fixes(found, rest));
    } else if (const size_t s = rest.find(' '); s != std::string::npos) {
        change({matlab_suppress(d->ed.buf.text(0, d->ed.buf.size()), std::strtoull(rest.c_str(), nullptr, 10), rest.substr(s + 1), verb == "file")});
    }
}

int MatlabCodeFeature::wait_ms() const {
    if (!due_ns_ || checking_ || !matlab_doc(docs_.front_doc())) return -1;
    const u64 now = now_ns();
    return now >= due_ns_ ? 0 : static_cast<int>((due_ns_ - now) / 1'000'000) + 1;
}

// The messages under the code they are of, as a language server's are, and
// in words after an error's line and the cursor's.
void MatlabCodeFeature::marks(FrameDesc& fd) {
    const Doc* front = docs_.front_doc();
    const u64 now = now_ns();
    if (matlab_doc(front)) {
        if (front->id != seen_doc_ || front->ed.revision() != seen_revision_) {
            due_ns_ = workspace_.config().matlab_checkcode && !served(*front) ? now + (front->id != seen_doc_ ? 0 : kPause) : 0;
            if (front->id != seen_doc_) read_project(front->ed.path);
            seen_doc_ = front->id, seen_revision_ = front->ed.revision();
        }
        if (due_ns_ && now >= due_ns_ && !checking_) look(*front, After::kMarks);
    }
    if (const Lsp& lsp = code_.language_servers(); matlab_doc(front) && served(*front) && (server_said_ != lsp.diagnostics_generation() || server_doc_ != front->id || server_revision_ != front->ed.revision()) && lsp.diagnosed()) {
        server_said_ = lsp.diagnostics_generation(), server_doc_ = front->id, server_revision_ = front->ed.revision();
        say(*front);
    }
    if (looks_.empty()) return;
    std::erase_if(looks_, [&](auto& l) {
        if (docs_.find_doc(l.first)) return false;
        if (l.second.problems) panels_.problems(&l.second.problems, "checkcode", {});
        return true;
    });
    if (notes_.size() > 200) notes_.clear();
    note_views_.resize(kViewsMost);
    deco_views_.resize(kViewsMost);
    for (u32 vi = 0; vi < fd.view_count && vi < kViewsMost; ++vi) {
        GridSpec& g = fd.views[vi].grid;
        const Doc* d = docs_.find_doc(g.doc);
        if (!matlab_doc(d) || served(*d)) continue;
        const auto it = looks_.find(d->id);
        if (it == looks_.end() || it->second.found.empty()) continue;
        std::vector<GridNote>& notes = note_views_[vi];
        std::vector<GridDeco>& decos = deco_views_[vi];
        notes.assign(g.notes.begin(), g.notes.end());
        decos.assign(g.decos.begin(), g.decos.end());
        const Buffer& b = d->ed.buf;
        auto say = [&](u64 line, const std::string& text, u32 ink) {
            Note& n = notes_[std::to_string(ink) + text];
            if (n.font != frame_.font().generation() || n.cells.empty()) {
                TextBox box;
                box.resize(width_of(text), 1);
                box.put(frame_.font(), 0, 0, text, ink);
                n.cells = std::move(box.cells);
                n.font = frame_.font().generation();
            }
            u32 col = d->ed.col_between(b.line_start(line), d->ed.line_end(line)) + 3;
            for (const GridNote& x : notes)
                if (x.line == line && x.row < 0) col = std::max(col, x.col + x.count + 2);
            notes.push_back({line, col, n.cells.data(), static_cast<u32>(n.cells.size())});
        };
        // (Typed in since: what is past the change is not known any more.)
        const u64 good = it->second.revision == d->ed.revision() ? ~0ull : d->ed.edit_log().changed_since(it->second.revision, d->ed.revision());
        const u64 cur = d == front ? b.line_of(d->ed.cursor()) : ~0ull;
        const bool words = workspace_.config().lsp_inline;
        for (const MlFinding& f : it->second.found) {
            if (f.from >= b.size() || f.to > good) continue;
            const u64 line = b.line_of(f.from);
            if (line < g.top_line || line >= g.bottom()) continue;
            const u64 start = b.line_start(line), end = std::min(std::max(f.to, f.from + 1), std::max(d->ed.line_end(line), f.from + 1));
            const u32 c0 = d->ed.col_between(start, f.from);
            decos.push_back({line, c0, std::max(c0 + 1, d->ed.col_between(start, end)), f.severity});
            if (words && (f.severity == 1 || line == cur) && std::ranges::none_of(notes, [&](const GridNote& x) { return x.line == line && x.row < 0; }))
                say(line, fit_text(f.message, 160) + (f.changes.empty() ? "" : "  \xE2\x80\xA2 fix: " + fit_text(f.fix, 60)), kInkDiagnostic + f.severity - 1u);
        }
        g.notes = notes;
        g.decos = decos;
    }
}

std::string MatlabCodeFeature::dump() {
    tasks_.settle_until([&] { return !busy() && !(wait_ms() >= 0); }, 20'000);
    const Doc* d = docs_.front_doc();
    const auto it = d ? looks_.find(d->id) : looks_.end();
    if (it == looks_.end() || !it->second.looked) return "checkcode: not checked";
    std::string s = "checkcode:";
    for (const MlFinding& f : it->second.found) s += " " + std::to_string(f.line + 1) + " " + f.id + (f.changes.empty() ? "" : " (fix)") + ";";
    if (it->second.found.empty()) s += " nothing";
    if (served(*d)) s += " (left to the language server)";
    return s;
}

// ---------------------------------------------------------------- calls

const MatlabCodeFeature::Front* MatlabCodeFeature::front() {
    const Doc* d = docs_.front_doc();
    if (!matlab_doc(d)) return nullptr;
    if (front_.doc != d->id || front_.revision != d->ed.revision() || !front_.file) {
        front_.text = d->ed.buf.text(0, d->ed.buf.size());
        front_.path = d->ed.path.empty() || is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path);
        front_.file = std::make_shared<const MlFile>(matlab_outline(front_.text));
        front_.doc = d->id, front_.revision = d->ed.revision();
    }
    read_project(front_.path);
    return &front_;
}

// The files a call in this one may be of, read off the main thread: the
// session folder's, or those of the folder its packages are in.
void MatlabCodeFeature::read_project(const std::string& path) {
    if (reading_ || path.empty() || is_remote(path)) return;
    const std::string own = matlab_entry(full_path(path)).folder;
    std::string root = workspace_.front_folder();
    if (root.empty() || is_remote(root) || !(own + "/").starts_with(root + "/")) root = own;
    if (root == root_ && now_ns() - read_ns_ < kReadAgain) return;
    if (root != root_) all_ = {}, open_read_.clear();
    root_ = root;
    reading_ = true;
    // (With no folder open, only the file's own and what is just under it.)
    const int depth = root == own ? 4 : 8;
    tasks_.job([this, root, depth](std::stop_token stop) -> std::function<void()> {
        auto files = std::make_shared<std::vector<MlEntry>>();
        for (const std::string& f : files_under(root, {".m"}, depth, kFilesMost)) {
            if (stop.stop_requested()) return {};
            std::string text;
            if (!fs_read(f, &text, kTextMost)) continue;
            if (!m_file_is_matlab(std::string_view(text).substr(0, text.find('\n')))) continue;
            MlEntry e = matlab_entry(f);
            e.file = std::make_shared<const MlFile>(matlab_outline(text));
            files->push_back(std::move(e));
        }
        return [this, root, files] {
            reading_ = false;
            read_ns_ = now_ns();
            if (root != root_) return;
            all_ = {}, open_read_.clear();
            for (MlEntry& e : *files) all_.add(std::move(e));
            status_.redraw();
        };
    });
}

// Those files, the open ones as they are now.
const MlProject& MatlabCodeFeature::project() {
    for (const Doc* d : docs_.open_docs()) {
        if (d->ed.path.empty() || !matlab_doc(d)) continue;
        const auto [it, fresh] = open_read_.try_emplace(d->id, 0);
        if (!fresh && it->second == d->ed.revision()) continue;
        it->second = d->ed.revision();
        MlEntry e = matlab_entry(is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path));
        e.file = d->id == front_.doc && front_.revision == d->ed.revision() && front_.file ? front_.file : std::make_shared<const MlFile>(matlab_outline(d->ed.buf.text(0, d->ed.buf.size())));
        all_.add(std::move(e));
    }
    return all_;
}

bool MatlabCodeFeature::names(bool asked, u64* from, u32* tail, std::vector<CompletionItem>* out) {
    const Front* f = front();
    if (!f) return false;
    const u64 at = docs_.front_doc()->ed.cursor();
    const std::optional<MlCall> call = matlab_call(f->text, at);
    if (!call) return false;
    const MlProject& all = project();
    const MlFound found = matlab_find(all, f->path, f->file, f->text, *call);
    if (!found || !found.fn->block) return false;
    const std::vector<MlOffer> offers = matlab_offers(matlab_whole(all, found), found.bound, *call, f->text, at, asked, from, tail);
    for (const MlOffer& o : offers) {
        CompletionItem it;
        it.label = it.filter = o.label;
        it.insert = o.insert;
        it.detail = o.detail;
        it.replace_from = *from;
        it.replace_tail = *tail;
        it.kind = o.value ? 12 : 5;  // (Value, Field)
        out->push_back(std::move(it));
    }
    return !offers.empty();
}

bool MatlabCodeFeature::signature(SignatureInfo* out) {
    const Front* f = front();
    if (!f) return false;
    const std::optional<MlCall> call = matlab_call(f->text, docs_.front_doc()->ed.cursor());
    if (!call) return false;
    const MlProject& all = project();
    const MlFound found = matlab_find(all, f->path, f->file, f->text, *call);
    if (!found || (!found.fn->block && served(*docs_.front_doc()))) return false;  // (with no block, a server says as much)
    const MlHint h = matlab_hint(matlab_whole(all, found), found.bound, *call);
    *out = {};
    out->label = h.label;
    out->param_start = h.from, out->param_end = h.to;
    out->count = 1;
    for (const std::string& a : h.about) out->doc.push_back({a});
    return true;
}

std::vector<std::string> MatlabCodeFeature::hover(u64 at) {
    const Front* f = front();
    if (!f) return {};
    std::vector<std::string> out;
    if (const Doc* d = docs_.front_doc(); !served(*d))
        if (const auto it = looks_.find(d->id); it != looks_.end() && it->second.revision == d->ed.revision())
            for (const MlFinding& m : it->second.found)
                if (at >= m.from && at < std::max(m.to, m.from + 1)) out.push_back(m.message + " (" + m.id + (m.changes.empty() ? ")" : "; fix: " + m.fix + ")"));
    if (const std::optional<MlCall> name = matlab_name_at(f->text, at)) {
        const MlProject& all = project();
        if (const MlFound found = matlab_find(all, f->path, f->file, f->text, *name); found && found.fn->block)
            for (std::string& l : matlab_describe(matlab_whole(all, found), found.bound)) out.push_back(std::move(l));
    }
    return out;
}

}  // namespace blit
