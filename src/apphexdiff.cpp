// The hex diff (milestone 24; hexdiff.hpp): two files' bytes compared in a
// tab, each change's rows of both in hex and as text, what is the same
// folded to a line; for two ELF files, the sections and symbols whose sizes
// changed, and the section and function each change is in.
//
// "Compare the bytes with another file…" compares the file in front with
// one chosen; and a binary file's diff in git (a file with a NUL in its
// first bytes, or an object, library or program by its name) is shown this
// way rather than as git's "Binary files differ". ]c and [c go to the next
// change and the one before.
#include <SDL3/SDL.h>

#include <cstring>
#include <mutex>
#include <thread>

#include "app.hpp"
#include "fsio.hpp"
#include "gitpanel.hpp"
#include "hexdiff.hpp"
#include "remote.hpp"
#include "wake.hpp"

namespace blit {

namespace {

constexpr u64 kHexMost = 2ull << 30;  // (bytes of each file compared, at most)

std::string leaf_of(const std::string& path) {
    const size_t slash = path.find_last_of('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

bool binary_name(const std::string& rel) {
    static const char* const ext[] = {".o", ".obj", ".a", ".so", ".dylib", ".dll", ".exe", ".elf", ".axf", ".out", ".bin", ".wasm", ".class", ".pyc", ".img", ".uf2", ".dfu", ".lib"};
    const size_t slash = rel.find_last_of('/');
    const std::string leaf = rel.substr(slash == std::string::npos ? 0 : slash + 1);
    for (const char* e : ext)
        if (leaf.size() > std::strlen(e) && leaf.ends_with(e)) return true;
    return leaf.find(".so.") != std::string::npos;
}

}  // namespace

struct HexDiffTab {
    std::string summary, why;
    std::vector<u64> hunk_lines;
    bool ready = false;
    char bracket = 0;  // (] or [ typed: c next)
};

struct App::HexUi {
    struct Done {
        u64 doc = 0;
        HexDiffText t;
        std::string why;
    };
    std::mutex mu;
    std::vector<Done> done;
    std::vector<std::jthread> workers;
    u32 working = 0;
};

// "Compare the bytes with another file…": the file in front with one chosen.
void App::hexdiff_pick() {
    const Doc* d = pane_->doc;
    const std::string a = d && !d->ed.path.empty() ? (is_remote(d->ed.path) ? d->ed.path : full_path(d->ed.path)) : std::string();
    if (a.empty()) return notify("Not a file", 1);
    find_choose(kFindOpen, "Compare the bytes of " + leaf_of(a) + " with", "", [this, a](const std::string& chosen) {
        if (chosen.empty()) return;
        const std::string b = is_remote(chosen) ? chosen : full_path(chosen);
        HexSide sa, sb;
        sa.path = a, sa.name = leaf_of(a);
        sb.path = b, sb.name = leaf_of(b) == sa.name ? "B" : leaf_of(b);
        hexdiff_run(hexdiff_tab(sa.name + " \xE2\x87\x84 " + sb.name + " (bytes)"), std::move(sa), std::move(sb));
    });
}

// A tab for a hex diff of that title (the one open, made again).
Doc& App::hexdiff_tab(const std::string& title) {
    for (const std::unique_ptr<Pane>& p : panes_)
        for (size_t i = 0; i < p->docs.size(); ++i)
            if (p->docs[i]->hexdiff && p->docs[i]->title == title) {
                focus_pane(p.get());
                tab_show(i);
                panel_focus(false);
                return *p->docs[i];
            }
    u64 id = 0;
    Doc* d = debug_tab(id, title.c_str());
    return *d;
}

// The two read (where they were not given) and compared, on a worker.
void App::hexdiff_run(Doc& d, HexSide a, HexSide b) {
    if (!hex_ui_) hex_ui_ = std::make_shared<HexUi>();
    std::shared_ptr<HexUi> ui = hex_ui_;
    d.hexdiff = std::make_shared<HexDiffTab>();
    debug_tab_fill(d, a.name + " \xE2\x87\x84 " + b.name + "  \xC2\xB7 comparing\xE2\x80\xA6", {0}, {4}, 0, 0);
    ++ui->working;
    const u64 doc = d.id;
    std::erase_if(ui->workers, [](std::jthread& th) { return !th.joinable(); });
    ui->workers.emplace_back([ui, doc, sa = std::move(a), sb = std::move(b)](std::stop_token stop) mutable {
        HexUi::Done done;
        done.doc = doc;
        for (HexSide* s : {&sa, &sb})
            if (!s->have && done.why.empty()) {
                std::string why;
                if (!fs_read_whole(s->path, &s->bytes, &why, kHexMost, stop)) done.why = s->name + ": " + (why.empty() ? std::string("it could not be read") : why);
            }
        if (done.why.empty()) {
            const std::vector<HexHunk> hunks = hex_diff(sa.bytes, sb.bytes, stop);
            if (stop.stop_requested()) return;
            done.t = hex_diff_lay(sa.bytes, sb.bytes, hunks, sa.name, sb.name);
        }
        std::lock_guard lock(ui->mu);
        ui->done.push_back(std::move(done));
        post_wake(Wake::kWorkbench);
    });
}

bool App::hexdiff_busy() const { return hex_ui_ && hex_ui_->working; }

void App::hexdiff_done() {
    if (!hex_ui_) return;
    HexUi& ui = *hex_ui_;
    std::vector<HexUi::Done> done;
    {
        std::lock_guard lock(ui.mu);
        done.swap(ui.done);
    }
    for (HexUi::Done& x : done) {
        ui.working = ui.working ? ui.working - 1 : 0;
        Doc* d = find_doc(x.doc);
        if (!d || !d->hexdiff) continue;
        HexDiffTab& t = *d->hexdiff;
        t.ready = true;
        t.why = x.why;
        if (!x.why.empty()) {
            t.summary = x.why;
            debug_tab_fill(*d, x.why, {0}, {3}, 0, 0);
            continue;
        }
        t.summary = x.t.summary;
        t.hunk_lines = x.t.hunk_lines;
        // (the cursor on the first change)
        debug_tab_fill(*d, std::move(x.t.text), std::move(x.t.off), std::move(x.t.style), t.hunk_lines.empty() ? 0 : static_cast<i64>(t.hunk_lines[0]), 0);
    }
    std::erase_if(ui.workers, [](std::jthread& th) { return !th.joinable(); });
}

bool App::hexdiff_key(const SDL_KeyboardEvent& k) {
    Doc* d = pane_->doc;
    if (!d || !d->hexdiff || (k.mod & (SDL_KMOD_CTRL | SDL_KMOD_ALT | SDL_KMOD_GUI))) return false;
    HexDiffTab& t = *d->hexdiff;
    const bool shift = (k.mod & SDL_KMOD_SHIFT) != 0;
    if (!shift && (k.key == SDLK_RIGHTBRACKET || k.key == SDLK_LEFTBRACKET)) {
        t.bracket = k.key == SDLK_RIGHTBRACKET ? ']' : '[';
        term_drop_text_ = true;
        return true;
    }
    const char bracket = t.bracket;
    t.bracket = 0;
    if (!bracket || shift || k.key != SDLK_C) return false;
    term_drop_text_ = true;
    if (t.hunk_lines.empty()) return notify(t.ready ? "No changes" : "Still comparing"), true;
    const u64 line = d->ed.buf.line_of(d->ed.cursor());
    u64 to = ~0ull;
    if (bracket == ']') {
        for (const u64 h : t.hunk_lines)
            if (h > line) {
                to = h;
                break;
            }
    } else {
        for (auto it = t.hunk_lines.rbegin(); it != t.hunk_lines.rend(); ++it)
            if (*it < line) {
                to = *it;
                break;
            }
    }
    if (to == ~0ull) return notify(bracket == ']' ? "The last change" : "The first change"), true;
    d->ed.move_to(d->ed.buf.line_start(to), false);
    scroll_to_cursor();
    dirty_ = true;
    return true;
}

// A binary file's diff in git, as a hex diff: the version at the commit (or
// the index's) got with git show, against the file (or the index's). False
// where the file is not binary, or it is not a file's diff.
bool App::git_binary_view(const std::vector<std::string>& args, const std::string& title, u8 kind, const std::string& rel, const std::string& root) {
    if (rel.empty() || root.empty() || args.empty() || args[0] != "diff") return false;
    const std::string file = root + "/" + rel;
    bool binary = binary_name(rel);
    if (!binary && !is_remote(root)) {
        std::string head;
        if (fs_read(file, &head, 8000)) binary = head.find('\0') != std::string::npos;
    }
    if (!binary) return false;
    std::string old_rev;
    if (kind == gitui::kViewStaged) {
        old_rev = "HEAD";
    } else if (kind == gitui::kViewOther) {
        const auto dd = std::ranges::find(args, std::string("--"));
        if (dd == args.begin() || dd == args.end() || (dd - 1)->starts_with("-") || (dd - 1)->find("..") != std::string::npos) return false;
        old_rev = *(dd - 1);
    }
    Doc& d = hexdiff_tab(title);
    d.hexdiff = std::make_shared<HexDiffTab>();
    debug_tab_fill(d, title + "  \xC2\xB7 reading\xE2\x80\xA6", {0}, {4}, 0, 0);
    HexWait& w = hex_waits_[d.id];
    w = {};
    w.a.name = old_rev.empty() ? "index" : old_rev.size() == 40 ? old_rev.substr(0, 10) : old_rev;
    w.a.have = true;
    git_.text(d.id, {"show", old_rev + ":" + rel}, {});
    ++w.waiting;
    if (kind == gitui::kViewStaged) {
        w.b.name = "staged", w.b.have = true;
        git_.text(d.id, {"show", ":" + rel}, {});
        ++w.waiting;
    } else {
        w.b.name = "now", w.b.path = file;
    }
    dirty_ = true;
    return true;
}

// (git show's answer for such a tab: the version's bytes; none where the
// file is not in that version, as for one added or taken out)
bool App::git_binary_text(u64 doc, bool ok, std::string text) {
    const auto it = hex_waits_.find(doc);
    if (it == hex_waits_.end()) return false;
    HexWait& w = it->second;
    HexSide& s = w.got++ == 0 ? w.a : w.b;
    if (ok) s.bytes = std::move(text);
    else s.name += " (none)";
    if (--w.waiting == 0) {
        Doc* d = find_doc(doc);
        if (d && d->hexdiff) hexdiff_run(*d, std::move(w.a), std::move(w.b));
        hex_waits_.erase(it);
    }
    return true;
}

// (The tests: the hex diff in front: what it found, the changes' count, the cursor's line.)
std::string App::hexdiff_dump() {
    const Doc* d = pane_->doc;
    if (!d || !d->hexdiff) return "no hex diff";
    const HexDiffTab& t = *d->hexdiff;
    if (!t.ready) return "comparing";
    const Editor& ed = d->ed;
    const u64 at = ed.buf.line_of(ed.cursor());
    const u64 b = ed.buf.line_start(at);
    return t.summary + " | at: " + ed.buf.text(b, ed.line_end(at) - b);
}

}  // namespace blit
