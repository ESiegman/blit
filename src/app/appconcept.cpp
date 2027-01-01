// "Show why a concept or requires failed": the front file is compiled with
// its own command, its compiler asked to say all it knows of a constraint,
// and what it says is put on the constraint's parts as the source has them
// (conceptfail.hpp): each concept over what it is made of, down to the
// expression that was false or could not be written, with what was met and
// what was never looked at. The failure shown is the one the cursor's line
// is of, else the only one, else one chosen from a list.
#include "appconcept.hpp"

#include <algorithm>
#include <filesystem>
#include <map>
#include <utility>

#include "doc.hpp"
#include "fsio.hpp"
#include "grid.hpp"
#include "missing.hpp"
#include "remote.hpp"
#include "strutil.hpp"

namespace blit {

namespace {

constexpr u8 kMain = 0, kAccent = 3, kQuiet = 4, kFailedInk = 5, kMetInk = 7;  // (view_fill's styles, and two of this tab's)

std::string checking(const std::string& path) { return "Compiling " + std::string(path_base(path)) + " to see which constraints fail\xE2\x80\xA6"; }

// A path the compiler wrote, as blit names the file.
std::string full(const std::string& path, const std::string& host, const std::string& dir) {
    const std::string there = path.starts_with('/') ? path : std::filesystem::path(dir + "/" + path).lexically_normal().string();
    return host.empty() ? there : remote_prefix(host) + there;
}

}  // namespace

void ConceptFeature::open(const Compile& compile) {
    Doc* const d = docs_.front_doc();
    if (!d) return;
    if (asking_) return status_.notify("Still compiling the last one");
    if (d->read_only || !d->has_own_text() || docs_.doc_language(*d) != "cpp") return status_.notify("Not a C++ file");
    if (d->ed.path.empty() || docs_.front_modified()) return status_.notify("What the compiler reads is the file on disk: save it first");
    Asked a;
    a.path = full_path(d->ed.path);
    a.line = static_cast<u32>(docs_.front_cursor_line()) + 1;
    source_ = d->id;
    asking_ = true;
    status_.notify(checking(a.path));
    compile(a.path, [this, a](FileCompile c) mutable {
        if (!c.found || c.command.empty()) return said(a, "No compiler command for " + std::string(path_base(a.path)));
        std::string there;
        split_remote(a.path, &a.host, &there);
        a.dir = std::move(c.dir);
        a.note = c.note(c.command[0]);
        c.command.insert(c.command.end(), c.extra.begin(), c.extra.end());
        run(std::move(a), std::move(c.command));
    });
}

// Which compiler it is decides how it is asked.
void ConceptFeature::run(Asked a, std::vector<std::string> argv) {
    const std::string host = a.host, dir = a.dir;
    std::vector<std::string> version{argv[0], "--version"};
    tasks_.host_run(host, std::move(version), dir, [this, a = std::move(a), argv = std::move(argv)](int code, const std::string& out, const std::string&) {
        if (code < 0 || code == 127) return said(a, not_installed(argv[0], a.host));
        tasks_.host_run(a.host, concept_command(argv, out), a.dir, [this, a](int failed, const std::string&, const std::string& err) {
            if (failed < 0) return said(a, err.empty() ? "The compiler could not be run" : err);
            read(a, failed == 0, err);
        });
    });
}

// The definitions it names read, and its notes put on their parts, on a worker.
void ConceptFeature::read(const Asked& a, bool ok, const std::string& out) {
    tasks_.job([this, a, ok, out](std::stop_token) -> std::function<void()> {
        std::vector<ConceptFailure> all = concept_failures(out, [&](const std::string& path) {
            std::string text;
            if (!fs_read(full(path, a.host, a.dir), &text, 16u << 20)) text.clear();
            return text;
        });
        // (Each place by the name blit has for its file.)
        std::map<std::string, std::string> names;
        auto name = [&](ConceptPlace& p) {
            if (p.path.empty()) return;
            std::string& n = names[p.path];
            if (n.empty()) n = full(p.path, a.host, a.dir);
            p.path = n;
        };
        for (ConceptFailure& f : all) {
            name(f.place);
            for (ConceptPlace& p : f.through) name(p);
            for (ConceptPart& p : f.parts) name(p.place);
        }
        std::string first;
        if (const size_t at = out.find("error: "); at != std::string::npos) first = out.substr(at + 7, out.find('\n', at) - at - 7);
        return [this, a, ok, all = std::move(all), first = std::move(first)]() mutable { pick(a, std::move(all), first, ok); };
    });
}

void ConceptFeature::pick(const Asked& a, std::vector<ConceptFailure> all, const std::string& first_error, bool ok) {
    const std::string leaf(path_base(a.path));
    if (all.empty()) return said(a, ok ? leaf + " compiles: no concept or requires fails in it" : "No concept or requires failed in " + leaf + ", the compiler's first error: " + (first_error.empty() ? "none it could be read from" : first_error));
    asking_ = false;
    status_.unnotify(checking(a.path));
    auto here = [&](const ConceptPlace& p) { return p.line == a.line && p.path == a.path; };
    std::vector<size_t> of;
    for (size_t i = 0; i < all.size(); ++i)
        if (here(all[i].place) || std::ranges::any_of(all[i].through, here)) of.push_back(i);
    if (of.empty())
        for (size_t i = 0; i < all.size(); ++i) of.push_back(i);
    if (of.size() == 1) return show(a, all[of[0]]);
    std::vector<std::string> items;
    std::vector<ConceptFailure> those;
    for (const size_t i : of) {
        const ConceptFailure& f = all[i];
        items.push_back(std::string(path_base(f.place.path)) + ":" + std::to_string(f.place.line) + "  " + f.message);
        those.push_back(std::move(all[i]));
    }
    status_.choose("Why did it fail", std::move(items), [this, a, those = std::move(those)](int i) {
        if (i >= 0 && static_cast<size_t>(i) < those.size()) show(a, those[static_cast<size_t>(i)]);
    });
}

void ConceptFeature::show(const Asked& a, const ConceptFailure& f) {
    std::string text;
    std::vector<u32> off;
    std::vector<u8> style;
    auto put = [&](u8 how, const std::string& what) {
        off.push_back(static_cast<u32>(text.size()));
        style.push_back(how);
        text += what;
    };
    places_.clear();
    auto line = [&](ConceptPlace at) {
        text += '\n';
        places_.push_back(std::move(at));
    };
    put(kAccent, std::string(path_base(f.place.path)) + ":" + std::to_string(f.place.line));
    put(kMain, "  " + f.message);
    line(f.place);
    for (const ConceptPlace& p : f.through)
        if (p.line != f.place.line || p.path != f.place.path) {
            put(kQuiet, "from " + std::string(path_base(p.path)) + ":" + std::to_string(p.line));
            line(p);
        }
    put(kQuiet, "\xE2\x9C\x97 failed   \xE2\x9C\x93 met   \xC2\xB7 not checked   Enter goes to its source");
    line({});
    line({});
    size_t first = places_.size();
    bool found = false;
    for (const ConceptPart& p : f.parts) {
        const bool failed = p.state == ConceptPart::kFailed, met = p.state == ConceptPart::kMet;
        put(kMain, std::string(static_cast<size_t>(p.depth) * 2, ' '));
        put(failed ? kFailedInk : met ? kMetInk : kQuiet, failed ? "\xE2\x9C\x97 " : met ? "\xE2\x9C\x93 " : "\xC2\xB7 ");
        put(failed ? kMain : kQuiet, p.text);
        if (!p.why.empty()) put(kQuiet, "   " + p.why);
        if (!std::exchange(found, true)) first = places_.size();
        line(p.place);
    }
    // (Beside the file, which keeps the keys.)
    const std::string title = "Why it failed: " + std::string(path_base(a.path)) + (a.note.empty() ? "" : " (" + a.note + ")");
    if (!panels_.tab_open(tab_)) {
        Pane* const editing = input_.keys_split();
        Pane* const into = layout_.split_beside(editing);
        layout_.split_lend(into ? into : editing);
        tab_ = 0;
        panels_.view_open(&tab_, title.c_str());
        input_.keys_back(editing);
    } else {
        layout_.tab_shown_there(tab_);
    }
    Doc* const tab = docs_.find_doc(tab_);
    if (!tab) return;
    tab->title = title;
    tab->no_numbers = true;
    panels_.view_fill(tab_, std::move(text), std::move(off), std::move(style), static_cast<i64>(first), 0);
    tab->style_bits[kFailedInk] = kInkDiagnostic << kCellInkShift;
    tab->style_bits[kMetInk] = kInkAdded << kCellInkShift;
}

void ConceptFeature::said(const Asked& a, const std::string& text) {
    asking_ = false;
    status_.unnotify(checking(a.path));
    status_.notify(text);
}

bool ConceptFeature::key(const SDL_KeyboardEvent& k) {
    if (k.key != SDLK_RETURN || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI | SDL_KMOD_SHIFT)) || !tab_ || !panels_.tab_in_front(tab_) || !panels_.view_keys()) return false;
    const i64 at = panels_.tab_cursor_line(tab_);
    if (at < 0 || static_cast<size_t>(at) >= places_.size() || !places_[static_cast<size_t>(at)].line) return true;
    const ConceptPlace p = places_[static_cast<size_t>(at)];
    // (In the file's own split, the tree kept beside it.)
    if (Pane* const split = layout_.tab_split(source_)) input_.keys_back(split);
    docs_.open_at(p.path, p.line - 1, p.col ? p.col - 1 : 0);
    return true;
}

}  // namespace blit
